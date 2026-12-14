#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of library_channel.py. Run: python3 tools/library_channel_test.py"""

import os
import shutil
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import library_channel  # noqa: E402


class LibraryChannelTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="library_channel_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def lib(self, data):
        path = os.path.join(self.dir, "lib.so")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_the_marker_names_the_channel(self):
        self.assertEqual("canary", library_channel.library_channel(
            self.lib(b"\0PHI-CLIENT-CHANNEL=canary\0x")))
        self.assertEqual("release", library_channel.library_channel(
            self.lib(b"a\0PHI-CLIENT-CHANNEL=release\0")))
        self.assertEqual("opensource", library_channel.library_channel(
            self.lib(b"\0PHI-CLIENT-CHANNEL=opensource\0")))

    def test_an_open_source_library_is_no_package_channel(self):
        self.assertIn("opensource", library_channel.CHANNELS)
        self.assertNotIn("opensource", library_channel.PACKAGE_CHANNELS)
        self.assertEqual(("canary", "release"),
                         library_channel.PACKAGE_CHANNELS)

    def test_no_marker_or_two_different_ones_is_no_channel(self):
        self.assertIsNone(library_channel.library_channel(self.lib(b"abc")))
        self.assertIsNone(library_channel.library_channel(self.lib(
            b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-CHANNEL=release\0")))
        self.assertIsNone(library_channel.library_channel(
            self.lib(b"PHI-CLIENT-CHANNEL=beta\0")))

    def test_the_forbidden_fragments_cover_both_test_switches_and_staging(self):
        # What a Release library must not carry: the two switches, the
        # staging domain and tenant, the staging client id.
        wanted = (b"skip-onb", b"phi-auth", b"auth.sta", b"er-stag.",
                  b"360ZYEcp", b"stag.phi")
        for fragment in wanted:
            self.assertIn(fragment, library_channel.RELEASE_FORBIDDEN)
            self.assertEqual([fragment.decode()],
                             library_channel.forbidden_strings(
                                 self.lib(b"\0x" + fragment + b"y\0")))
        self.assertEqual([], library_channel.forbidden_strings(
            self.lib(b"auth.phibrowser.com")))


if __name__ == "__main__":
    unittest.main()
