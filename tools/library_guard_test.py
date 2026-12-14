#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of library_guard.py. Run: python3 tools/library_guard_test.py

Each test builds a tiny client repo and framework build directory in a
temporary directory; mtimes are set explicitly, never by sleeping.
"""

import json
import os
import shutil
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import library_guard  # noqa: E402

T0 = 1_700_000_000


class GuardTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="library_guard_test.")
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.repo = os.path.join(self.dir, "repo")
        self.src = os.path.join(self.dir, "framework")
        self.lock = os.path.join(self.repo, "framework.lock")
        self.build_dir = os.path.join(self.src, "out", "gn")
        self.chrome = os.path.join(self.build_dir, "chrome")
        self.installed = os.path.join(self.build_dir, "libphi_client.so")
        self.built = os.path.join(self.repo, "out", "x64", "libphi_client.so")
        self.checkout = os.path.join(self.repo, ".claude",
                                     "framework-checkout.json")
        self.write(self.lock, json.dumps({"abi_version": 14}), T0)
        self.write(self.checkout, json.dumps(
            {"chromium_src": self.src, "gn_out": "out/gn"}), T0)
        self.write(self.chrome, "chrome", T0)
        self.write(self.installed, "library", T0 + 100)
        self.write(self.built, "library", T0 + 100)
        self.sources = [
            os.path.join(self.repo, "client", "a.cc"),
            os.path.join(self.repo, "protocol", "p.h"),
            os.path.join(self.repo, "phi-client-core", "core", "c.cc"),
            os.path.join(self.repo, "ui", "src", "app.ts"),
            os.path.join(self.repo, "ui", "index.html"),
            os.path.join(self.repo, "client", "exports.map"),
        ]
        for path in self.sources:
            self.write(path, "x", T0 + 10)
        self.write(os.path.join(self.repo, "ui", "dist", "index.js"), "x",
                   T0 + 50)

    def write(self, path, text, mtime):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        os.utime(path, (mtime, mtime))

    def check(self, chrome=None):
        return library_guard.check(chrome or self.chrome, self.repo,
                                   self.lock, "x64")

    def test_fresh_library_passes(self):
        info, problems = self.check()
        self.assertEqual(problems, [])
        self.assertEqual(info["library_guard"], "fresh")

    def test_installed_library_that_differs_blocks(self):
        self.write(self.installed, "an older library", T0 + 90)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("build-client.py --install " + self.build_dir,
                      problems[0])

    def test_missing_installed_library_is_not_the_guards_business(self):
        os.remove(self.installed)
        info, problems = self.check()
        self.assertEqual(problems, [])  # doctor reports it.
        self.assertEqual(info["library_guard"], "no installed library")

    def test_no_built_library_blocks(self):
        os.remove(self.built)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("build-client.py --install " + self.build_dir,
                      problems[0])

    def test_edited_source_blocks_even_when_installed_equals_built(self):
        for path in self.sources:
            self.write(path, "edited", T0 + 200)
            _, problems = self.check()
            self.assertEqual(len(problems), 1, path)
            self.assertIn(os.path.relpath(path, self.repo), problems[0])
            self.write(path, "x", T0 + 10)

    def test_page_source_newer_than_the_built_page_blocks(self):
        # build-client.py --skip-ui relinked the library but the page was
        # not rebuilt.
        self.write(self.sources[3], "edited", T0 + 60)
        self.write(self.built, "library", T0 + 300)
        self.write(self.installed, "library", T0 + 300)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("ui/dist", problems[0])

    def test_built_page_newer_than_the_library_blocks(self):
        self.write(os.path.join(self.repo, "ui", "dist", "index.js"), "y",
                   T0 + 150)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("ui/dist is newer than the library", problems[0])

    def test_no_built_page_blocks_when_the_page_has_sources(self):
        shutil.rmtree(os.path.join(self.repo, "ui", "dist"))
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("no built page", problems[0])

    def test_files_that_are_not_library_inputs_are_ignored(self):
        for path in ("client/test/t.cc", "client/demo/d.cc",
                     "phi-client-core/tests/t.cc", "ui/node_modules/m.js",
                     "ui/src/app.test.ts", "client/notes.md"):
            self.write(os.path.join(self.repo, path), "x", T0 + 500)
        _, problems = self.check()
        self.assertEqual(problems, [])

    def test_chrome_outside_the_framework_checkout_is_not_guarded(self):
        package = os.path.join(self.dir, "dist", "phi", "chrome")
        self.write(package, "chrome", T0)
        self.write(os.path.join(os.path.dirname(package),
                                "libphi_client.so"), "older", T0)
        info, problems = self.check(package)
        self.assertEqual(problems, [])
        self.assertEqual(info["library_guard"],
                         "skipped: chrome is outside the framework checkout")

    def test_chrome_in_another_build_of_the_checkout_is_guarded(self):
        other = os.path.join(self.src, "out", "other", "chrome")
        self.write(other, "chrome", T0)
        self.write(os.path.join(os.path.dirname(other), "libphi_client.so"),
                   "older", T0)
        _, problems = self.check(other)
        self.assertEqual(len(problems), 1)

    def test_a_missing_input_directory_blocks(self):
        # A check that looked at nothing is not a pass.
        for name in ("client", "protocol", "phi-client-core"):
            moved = os.path.join(self.dir, "moved-" + name)
            os.rename(os.path.join(self.repo, name), moved)
            _, problems = self.check()
            self.assertEqual(len(problems), 1, name)
            self.assertIn("no sources found in " + name, problems[0])
            os.rename(moved, os.path.join(self.repo, name))

    def test_an_unreadable_lock_blocks(self):
        os.remove(self.lock)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("framework.lock", problems[0])

    def test_no_checkout_description_blocks(self):
        os.remove(self.checkout)
        _, problems = self.check()
        self.assertEqual(len(problems), 1)
        self.assertIn("no checkout of the framework's source", problems[0])
        self.assertNotIn(".claude", problems[0])


class DemoGuardTest(GuardTest):
    """The overlay demo library out/<arch>-overlay-demo is judged like the
    installed one, with the demo sources, framework.lock and the interface
    header of the framework as inputs too."""
    HEADER = os.path.join("chrome", "browser", "phinomenon", "phi_framework",
                          "phi_linux_shell_api.h")

    def setUp(self):
        super().setUp()
        self.demo = os.path.join(self.repo, "out", "x64-overlay-demo",
                                 "libphi_client.so")
        self.write(self.demo, "demo", T0 + 100)
        self.write(os.path.join(self.src, self.HEADER), "h", T0 + 20)
        self.write(os.path.join(self.repo, "client", "demo", "d.cc"), "x",
                   T0 + 10)

    def check_demo(self):
        return library_guard.check_demo(self.repo, self.lock, "x64")

    def test_a_fresh_demo_library_passes(self):
        self.assertEqual([], self.check_demo())

    def test_a_missing_demo_library_names_the_one_command(self):
        os.remove(self.demo)
        problems = self.check_demo()
        self.assertEqual(1, len(problems))
        self.assertIn("python3 build-client.py --overlay-demo", problems[0])

    def test_each_input_newer_than_the_library_makes_it_stale(self):
        inputs = self.sources + [
            os.path.join(self.repo, "client", "demo", "d.cc"), self.lock,
            self.checkout, os.path.join(self.src, self.HEADER)]
        for path in inputs:
            old = os.path.getmtime(path)
            os.utime(path, (T0 + 200, T0 + 200))
            problems = self.check_demo()
            self.assertEqual(1, len(problems), path)
            self.assertIn("stale", problems[0])
            self.assertIn("python3 build-client.py --overlay-demo",
                          problems[0])
            os.utime(path, (old, old))

    def test_the_shipped_library_check_still_ignores_the_demo_sources(self):
        self.write(os.path.join(self.repo, "client", "demo", "d.cc"), "x",
                   T0 + 200)
        self.assertEqual([], self.check()[1])

    def test_a_check_that_found_no_sources_is_not_a_pass(self):
        shutil.rmtree(os.path.join(self.repo, "client"))
        problems = self.check_demo()
        self.assertTrue(any("no sources" in p for p in problems), problems)


if __name__ == "__main__":
    unittest.main()
