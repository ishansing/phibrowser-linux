#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of framework_base.py. Run: python3 tools/framework_base_test.py

Each test writes a framework.lock and the checkout description beside it,
which names a small git repository standing in for the framework, then runs
the script as a command.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS_DIR)

import framework_base  # noqa: E402


def git(repo, *args):
    return subprocess.run(
        ["git", "-C", repo, "-c", "user.name=test",
         "-c", "user.email=test@example.com"] + list(args),
        check=True, capture_output=True, text=True).stdout.strip()


class FrameworkBaseTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="framework_base_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.framework = os.path.join(self.dir, "framework")
        os.makedirs(self.framework)
        git(self.framework, "init", "-q", "-b", "linux/m1")
        git(self.framework, "commit", "-q", "--allow-empty", "-m", "upstream")
        self.fork_point = git(self.framework, "rev-parse", "HEAD")
        git(self.framework, "branch", "phi-r156")
        git(self.framework, "commit", "-q", "--allow-empty", "-m",
            "linux work")
        # The base branch moves on after the fork point.
        git(self.framework, "checkout", "-q", "phi-r156")
        git(self.framework, "commit", "-q", "--allow-empty", "-m",
            "later upstream")
        git(self.framework, "checkout", "-q", "linux/m1")

    def run_script(self, **fields):
        lock = {"kind": "local-checkout", "chromium_src": self.framework}
        lock.update(fields)
        lock_path = os.path.join(self.dir, "framework.lock")
        framework_base.write_lock_pair(lock_path, lock)
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "framework_base.py"),
             "--lock", lock_path],
            capture_output=True, text=True)

    def test_prints_the_merge_base_with_the_named_branch(self):
        result = self.run_script(framework_base="phi-r156")
        self.assertEqual((0, self.fork_point + "\n"),
                         (result.returncode, result.stdout))

    def test_a_lock_without_framework_base_fails_and_says_so(self):
        result = self.run_script()
        self.assertEqual(1, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertTrue(result.stderr.startswith(
            'framework_base: .claude/framework-checkout.json has no '
            '"framework_base"'),
            result.stderr)

    def test_a_branch_the_framework_does_not_have_fails_and_says_so(self):
        result = self.run_script(framework_base="origin/missing")
        self.assertEqual(1, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertTrue(result.stderr.startswith(
            "framework_base: .claude/framework-checkout.json names "
            "framework_base "
            "'origin/missing', which does not exist in " + self.framework),
            result.stderr)


    def test_a_description_without_chromium_src_fails_and_says_so(self):
        lock_path = os.path.join(self.dir, "framework.lock")
        with open(lock_path, "w") as f:
            f.write("{}")
        path = os.path.join(self.dir, ".claude", "framework-checkout.json")
        os.makedirs(os.path.dirname(path))
        for text in ('{"framework_base": "phi-r156"}', "[]"):
            with self.subTest(text):
                with open(path, "w") as f:
                    f.write(text)
                result = subprocess.run(
                    [sys.executable,
                     os.path.join(TOOLS_DIR, "framework_base.py"),
                     "--lock", lock_path], capture_output=True, text=True)
                self.assertEqual(1, result.returncode)
                self.assertTrue(result.stderr.startswith(
                    "framework_base: cannot read %s: " % path), result.stderr)

    def test_a_missing_lock_fails_and_says_so(self):
        result = subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "framework_base.py"),
             "--lock", os.path.join(self.dir, "none.lock")],
            capture_output=True, text=True)
        self.assertEqual(1, result.returncode)
        self.assertTrue(result.stderr.startswith(
            "framework_base: cannot read "
            + os.path.join(self.dir, "none.lock")), result.stderr)


class GnOutTest(unittest.TestCase):
    """framework_base.gn_out() and chrome_path(): the framework's build
    directory comes from the lock, never from a constant."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="gn_out_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.lock = os.path.join(self.dir, "framework.lock")

    def write_lock(self, **fields):
        lock = {"chromium_src": "/fw/src"}
        lock.update(fields)
        framework_base.write_lock_pair(self.lock, lock)

    def test_the_build_directory_and_browser_come_from_the_lock(self):
        self.write_lock(gn_out="out/Default")
        self.assertEqual("out/Default", framework_base.gn_out(self.lock))
        self.assertEqual("/fw/src/out/Default/chrome",
                         framework_base.chrome_path(self.lock))

    def test_a_lock_without_gn_out_is_an_error_not_a_default(self):
        self.write_lock()
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "gn_out"):
            framework_base.gn_out(self.lock)

    def test_a_gn_out_that_leaves_the_checkout_is_an_error(self):
        for bad in ("", "/abs/out", "../out", "out/../../x", 7, None):
            self.write_lock(gn_out=bad)
            with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                        "gn_out"):
                framework_base.gn_out(self.lock)


def release_section(tag="", x64_sha="", arm64_sha=""):
    return {"repository": "phibrowser/phibrowser-framework", "tag": tag,
            "assets": {
                "x64": {"name": "phi-browser-framework-linux-x64.tar.gz",
                        "sha256": x64_sha},
                "arm64": {"name": "phi-browser-framework-linux-arm64.tar.gz",
                          "sha256": arm64_sha}}}


class ReleaseTest(unittest.TestCase):
    """framework_base.release(): the published kit the lock names."""

    SHA = "ab" * 32

    def test_the_arch_asset_is_returned_with_repository_and_tag(self):
        lock = {"release": release_section("linux-v0.1.4.3626", self.SHA)}
        self.assertEqual(
            {"repository": "phibrowser/phibrowser-framework",
             "tag": "linux-v0.1.4.3626",
             "name": "phi-browser-framework-linux-x64.tar.gz",
             "sha256": self.SHA},
            framework_base.release(lock, "x64"))
        self.assertEqual("", framework_base.release(lock, "arm64")["sha256"])

    def test_an_empty_tag_and_sha256_are_valid(self):
        self.assertEqual("", framework_base.release(
            {"release": release_section()}, "arm64")["tag"])

    def test_a_lock_without_release_is_an_error(self):
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    'no "release"'):
            framework_base.release({}, "x64")

    def test_each_malformed_field_is_an_error_naming_it(self):
        def broken(change):
            section = release_section()
            change(section)
            return {"release": section}

        cases = {
            "repository": lambda s: s.update(repository="no-slash"),
            "tag": lambda s: s.update(tag=7),
            "name": lambda s: s["assets"]["x64"].update(
                name="phi-browser-framework-linux-arm64.tar.gz"),
            "sha256": lambda s: s["assets"]["x64"].update(sha256="abc"),
            "assets": lambda s: s["assets"].pop("x64"),
        }
        for field, change in cases.items():
            with self.subTest(field):
                with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                            field):
                    framework_base.release(broken(change), "x64")

    def test_an_upper_case_sha256_is_an_error(self):
        lock = {"release": release_section("t", self.SHA.upper())}
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "sha256"):
            framework_base.release(lock, "x64")


class HeaderAbiTest(unittest.TestCase):
    """framework_base.header_abi_versions(): the two ABI numbers of the
    interface headers, in a checkout or in a kit's include/."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="header_abi_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, text):
        with open(os.path.join(self.dir, name), "w") as f:
            f.write(text)

    def test_both_numbers_are_read(self):
        self.write("phi_framework_api.h",
                   "inline constexpr uint32_t kPhiFrameworkAbiVersion = 14;\n")
        self.write("phi_linux_shell_api.h",
                   "inline constexpr uint32_t kPhiLinuxShellAbiVersion = 31;"
                   "\n")
        self.assertEqual((14, 31),
                         framework_base.header_abi_versions(self.dir))

    def test_a_missing_or_silent_header_is_an_error_naming_it(self):
        self.write("phi_framework_api.h", "// nothing\n")
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "phi_framework_api.h defines no "
                                    "kPhiFrameworkAbiVersion"):
            framework_base.header_abi_versions(self.dir)
        self.write("phi_framework_api.h",
                   "inline constexpr uint32_t kPhiFrameworkAbiVersion = 14;\n")
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "phi_linux_shell_api.h"):
            framework_base.header_abi_versions(self.dir)


GOOD_INFO = {"framework_commit": "2f6aaab9a680de763988a74d6a9199d47d3dfaef",
             "chrome_version": "158.0.8127.127", "abi_version": 14,
             "linux_shell_abi_version": 31, "arch": "x64"}


class KitInfoTest(unittest.TestCase):
    """framework_base.read_kit_info(): a kit's phi-framework.json."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="kit_info_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.path = os.path.join(self.dir, "phi-framework.json")

    def read(self, info):
        with open(self.path, "w") as f:
            json.dump(info, f)
        return framework_base.read_kit_info(self.path)

    def test_a_good_file_is_read(self):
        self.assertEqual(GOOD_INFO, self.read(GOOD_INFO))
        self.assertTrue(self.read(dict(GOOD_INFO, development=True))
                        ["development"])

    def test_each_bad_field_is_an_error_naming_it(self):
        for field, value in (("framework_commit", "2f6aaab9"),
                             ("chrome_version", "158.0.8127"),
                             ("chrome_version", "158.0.8127.x"),
                             ("abi_version", "14"),
                             ("linux_shell_abi_version", None),
                             ("arch", "x86_64"),
                             ("development", "yes")):
            with self.subTest(field=field, value=value):
                with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                            field):
                    self.read(dict(GOOD_INFO, **{field: value}))

    def test_an_unreadable_file_is_an_error(self):
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "cannot read"):
            framework_base.read_kit_info(self.path)


class RequireCheckoutTest(unittest.TestCase):
    """framework_base.require_checkout(): the tools that need the
    framework's source need the checkout the lock names."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="require_checkout_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.lock = os.path.join(self.dir, "framework.lock")

    def write_lock(self, src):
        framework_base.write_lock_pair(self.lock, {"chromium_src": src})

    def test_an_existing_checkout_is_returned(self):
        self.write_lock(self.dir)
        self.assertEqual(self.dir, framework_base.require_checkout(
            "--check", self.lock))

    def test_a_missing_checkout_refuses_in_one_line_naming_the_tool(self):
        self.write_lock(os.path.join(self.dir, "nonexistent"))
        with self.assertRaises(framework_base.FrameworkBaseError) as raised:
            framework_base.require_checkout("--tidy", self.lock)
        self.assertEqual(
            "--tidy needs a checkout of the framework's source "
            "(docs/BUILD.md, \"What needs the framework's source\")",
            str(raised.exception))


class CheckoutDescriptionTest(unittest.TestCase):
    """The lock and the checkout description: the checkout's fields come
    only from the description beside the lock (or the file
    PHI_FRAMEWORK_CHECKOUT names, for this repository's lock)."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="checkout_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.lock = os.path.join(self.dir, "framework.lock")
        self.described = os.path.join(self.dir, ".claude",
                                    "framework-checkout.json")
        with open(self.lock, "w") as f:
            json.dump({"abi_version": 14, "linux_shell_abi_version": 31}, f)

    def write_description(self, path=None, **fields):
        path = path or self.described
        os.makedirs(os.path.dirname(path), exist_ok=True)
        checkout = {"chromium_src": "/fw/src", "commit": "c" * 40}
        checkout.update(fields)
        with open(path, "w") as f:
            json.dump(checkout, f)
        return path

    def test_the_description_beside_the_lock_gives_the_checkout(self):
        self.write_description(gn_out="out/gn")
        lock = framework_base.read_lock(self.lock)
        self.assertEqual(("/fw/src", "c" * 40, 14),
                         (lock["chromium_src"], lock["commit"],
                          lock["abi_version"]))
        self.assertEqual("/fw/src", framework_base.chromium_src(self.lock))
        self.assertEqual("/fw/src/out/gn/chrome",
                         framework_base.chrome_path(self.lock))
        self.assertEqual(self.described,
                         framework_base.checkout_path(self.lock, {}))

    def test_the_environment_names_the_file_for_this_repositorys_lock(self):
        named = self.write_description(
            os.path.join(self.dir, "elsewhere.json"),
            chromium_src="/named/src")
        environ = {"PHI_FRAMEWORK_CHECKOUT": named}
        self.assertEqual(named, framework_base.checkout_path(
            framework_base.LOCK, environ))
        # Another lock (a test's) keeps its own file.
        self.assertEqual(self.described,
                         framework_base.checkout_path(self.lock, environ))

    def test_a_named_file_that_is_missing_is_an_error(self):
        missing = os.path.join(self.dir, "none.json")
        with unittest.mock.patch.dict(
                os.environ, {"PHI_FRAMEWORK_CHECKOUT": missing}):
            with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                        "PHI_FRAMEWORK_CHECKOUT"):
                framework_base.read_checkout(framework_base.LOCK)

    def test_without_the_description_there_is_no_checkout(self):
        self.assertIsNone(framework_base.read_checkout(self.lock))
        lock = framework_base.read_lock(self.lock)
        self.assertFalse(set(framework_base.CHECKOUT_FIELDS) & set(lock))
        with self.assertRaises(framework_base.FrameworkBaseError) as raised:
            framework_base.chromium_src(self.lock)
        self.assertEqual(
            "no checkout of the framework's source is described "
            "(docs/BUILD.md, \"What needs the framework's source\")",
            str(raised.exception))
        with self.assertRaises(framework_base.FrameworkBaseError) as raised:
            framework_base.require_checkout("--tidy", self.lock)
        self.assertEqual(framework_base.needs_framework_source("--tidy"),
                         str(raised.exception))

    def test_a_description_without_chromium_src_is_an_error(self):
        self.write_description(chromium_src=None)
        with self.assertRaisesRegex(framework_base.FrameworkBaseError,
                                    "chromium_src"):
            framework_base.read_lock(self.lock)

    def test_a_public_lock_that_names_a_checkout_field_is_refused(self):
        for field in framework_base.CHECKOUT_FIELDS:
            with self.subTest(field):
                with open(self.lock, "w") as f:
                    json.dump({"abi_version": 14, field: "x"}, f)
                with self.assertRaisesRegex(
                        framework_base.FrameworkBaseError, field):
                    framework_base.read_lock(self.lock)

    def test_write_lock_pair_splits_the_fields(self):
        framework_base.write_lock_pair(self.lock, {
            "chromium_src": "/s", "gn_out": "out/x", "abi_version": 3,
            "release": {}})
        with open(self.lock) as f:
            self.assertEqual({"abi_version": 3, "release": {}}, json.load(f))
        with open(self.described) as f:
            self.assertEqual({"chromium_src": "/s", "gn_out": "out/x"},
                             json.load(f))
        framework_base.write_lock_pair(self.lock, {"abi_version": 4})
        self.assertFalse(os.path.exists(self.described))

    def test_this_repositorys_public_lock_names_no_checkout_and_no_path(self):
        with open(framework_base.LOCK) as f:
            lock = json.load(f)
        self.assertFalse(set(framework_base.CHECKOUT_FIELDS) & set(lock))

        def strings(value):
            if isinstance(value, dict):
                for item in value.values():
                    yield from strings(item)
            elif isinstance(value, list):
                for item in value:
                    yield from strings(item)
            elif isinstance(value, str):
                yield value
        for text in strings(lock):
            self.assertFalse(text.startswith("/") or "/out/" in text
                             or "linux/" in text, text)


if __name__ == "__main__":
    unittest.main()
