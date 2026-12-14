#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of framework_version.py. Run: python3 tools/framework_version_test.py
"""

import os
import shutil
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import framework_version  # noqa: E402

HEAD = "45771eb71560af9d2c9c88e742f99f65ca0d86a1"
# chrome/VERSION of the framework at HEAD above.
VERSION = "MAJOR=158\nMINOR=0\nBUILD=8127\nPATCH=106\n"


class FrameworkVersionTest(unittest.TestCase):
    def setUp(self):
        self.src = tempfile.mkdtemp(prefix="framework_version_test.")
        self.addCleanup(shutil.rmtree, self.src)

    def write_version(self, text):
        os.makedirs(os.path.join(self.src, "chrome"), exist_ok=True)
        with open(os.path.join(self.src, "chrome", "VERSION"), "w") as f:
            f.write(text)

    def test_the_chromium_version_is_the_four_numbers_of_chrome_version(self):
        self.write_version(VERSION)
        self.assertEqual("158.0.8127.106",
                         framework_version.chromium_version(self.src))

    def test_the_order_of_the_lines_does_not_matter(self):
        self.write_version("PATCH=106\nBUILD=8127\nMINOR=0\nMAJOR=158\n")
        self.assertEqual("158.0.8127.106",
                         framework_version.chromium_version(self.src))

    def test_a_missing_file_fails_with_a_message(self):
        with self.assertRaises(SystemExit) as raised:
            framework_version.chromium_version(self.src)
        self.assertIn("chrome/VERSION", str(raised.exception))

    def test_a_missing_or_wrong_number_fails(self):
        for text in ("MAJOR=158\nMINOR=0\nBUILD=8127\n",
                     "MAJOR=158\nMINOR=0\nBUILD=8127\nPATCH=1x\n",
                     'MAJOR=158\nMINOR=0\nBUILD=8127\nPATCH="1"\n'):
            self.write_version(text)
            with self.assertRaises(SystemExit, msg=text):
                framework_version.chromium_version(self.src)

    def test_the_flags_define_both_values_as_string_literals(self):
        self.write_version(VERSION)
        self.assertEqual(
            ['-DPHI_CLIENT_CHROMIUM_VERSION="158.0.8127.106"',
             '-DPHI_CLIENT_FRAMEWORK_COMMIT="45771eb71560"'],
            framework_version.flags(self.src, HEAD))

    def test_a_head_that_is_no_full_hash_fails(self):
        self.write_version(VERSION)
        for head in ("", HEAD[:12], HEAD.upper(), HEAD + "\n", "x" * 40):
            with self.assertRaises(SystemExit, msg=repr(head)):
                framework_version.flags(self.src, head)


    def test_a_kits_version_is_checked_as_the_checkouts(self):
        self.assertEqual(
            ['-DPHI_CLIENT_CHROMIUM_VERSION="158.0.8127.106"',
             '-DPHI_CLIENT_FRAMEWORK_COMMIT="45771eb71560"'],
            framework_version.flags_for("158.0.8127.106", HEAD))
        for version in ("158.0.8127", "158.0.8127.x", "01.0.0.0", None):
            with self.assertRaises(SystemExit, msg=repr(version)):
                framework_version.flags_for(version, HEAD)

if __name__ == "__main__":
    unittest.main()
