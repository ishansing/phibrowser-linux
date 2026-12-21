#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of build_number.py. Run: python3 tools/build_number_test.py"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(TOOLS_DIR)
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import build_number  # noqa: E402


class StampNumberTest(unittest.TestCase):
    def test_a_number_of_one_or_more_is_taken(self):
        for text in ("1", "49", "9999", "100"):
            self.assertEqual(text, build_number.stamp_number(text))

    def test_zero_and_what_is_no_number_exit_saying_what_to_pass(self):
        for text in ("0", "", "abc", "-3", "07", "4 ", "1.5"):
            with self.subTest(text):
                with self.assertRaises(SystemExit) as raised:
                    build_number.stamp_number(text)
                self.assertIn("build number", str(raised.exception))
                self.assertIn("1 or more", str(raised.exception))


class MarkerTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="build_number_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def lib(self, data):
        path = os.path.join(self.dir, "lib.so")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_the_stamped_number_is_read_from_the_marker(self):
        self.assertEqual("1234", build_number.library_build(
            self.lib(b"x\0PHI-CLIENT-BUILD=1234\0y")))

    def test_no_marker_or_two_different_ones_or_a_bad_one_give_none(self):
        self.assertIsNone(build_number.library_build(self.lib(b"abc")))
        self.assertIsNone(build_number.library_build(self.lib(
            b"PHI-CLIENT-BUILD=1\0PHI-CLIENT-BUILD=2\0")))
        self.assertIsNone(build_number.library_build(self.lib(
            b"PHI-CLIENT-BUILD=1x\0")))
        self.assertIsNone(build_number.library_build(self.lib(
            b"PHI-CLIENT-BUILD=\0")))

    def test_the_stamp_is_digits_only(self):
        self.assertEqual("0", build_number.check_number("0"))
        for bad in ("", "1.2", "-1", "x", "1 2", "01x"):
            with self.assertRaises(SystemExit):
                build_number.check_number(bad)


COMPILER = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")


@unittest.skipUnless(COMPILER, "no C++ compiler on PATH")
class HeaderTest(unittest.TestCase):
    """client/phi_version.h and client/build_marker.cc compiled on the host,
    with and without the define build-client.py passes for a package build."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="build_number_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def preprocess(self, *defines):
        probe = os.path.join(self.dir, "probe.cc")
        with open(probe, "w") as f:
            f.write('#include "client/phi_version.h"\n'
                    "const char* const kProbe = phi_client::kPhiBuild;\n")
        done = subprocess.run(
            [COMPILER, "-std=c++17", "-E", "-P", "-I" + REPO] + list(defines)
            + [probe], check=True, capture_output=True, text=True)
        return done.stdout

    def marker(self, *defines):
        obj = os.path.join(self.dir, "marker.o")
        subprocess.run(
            [COMPILER, "-std=c++17", "-c", "-I" + REPO] + list(defines)
            + [os.path.join(REPO, "client", "build_marker.cc"), "-o", obj],
            check=True, capture_output=True)
        return build_number.library_build(obj)

    def test_without_the_define_the_build_is_0_and_so_is_the_marker(self):
        self.assertIn('kPhiBuild[] = "0"', self.preprocess())
        self.assertEqual("0", self.marker())

    def test_with_the_define_both_say_the_number(self):
        define = "-D" + build_number.DEFINE + "=1234"
        self.assertIn('kPhiBuild[] = "1234"', self.preprocess(define))
        self.assertEqual("1234", self.marker(define))


if __name__ == "__main__":
    unittest.main()
