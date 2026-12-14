#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of unified_diff.py. Run: python3 tools/unified_diff_test.py

Each test parses the output of a real git diff -U0 in a temporary repository,
so the paths are quoted exactly as git quotes them.
"""

import os
import shutil
import subprocess
import tempfile
import unittest

import unified_diff
from unified_diff import Line


class ParseTest(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp(prefix="unified_diff_test.")
        self.addCleanup(shutil.rmtree, self.repo)
        self.git("init", "-q")
        self.git("commit", "-q", "--allow-empty", "-m", "empty")

    def git(self, *args):
        return subprocess.run(
            ["git", "-C", self.repo, "-c", "user.name=test",
             "-c", "user.email=test@example.com"] + list(args),
            check=True, capture_output=True)

    def write(self, path, text):
        full = os.path.join(self.repo, path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w", encoding="utf-8") as f:
            f.write(text)

    def diff(self):
        self.git("add", "-A")
        output = self.git("-c", "core.quotePath=false", "diff", "-U0",
                          "--no-color", "--no-ext-diff", "--no-renames",
                          "--cached", "HEAD").stdout
        return unified_diff.parse(output.decode("utf-8", "surrogateescape"))

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "change")

    def test_added_lines_carry_their_path_and_new_line_number(self):
        self.write("a.txt", "one\ntwo\nthree\n")
        self.commit()
        self.write("a.txt", "one\nTWO\nthree\nfour\n")
        diff = self.diff()
        self.assertEqual([Line("a.txt", 2, "TWO"), Line("a.txt", 4, "four")],
                         diff.added)
        self.assertEqual([Line("a.txt", 2, "two")], diff.removed)

    def test_a_path_with_a_space_loses_the_trailing_tab(self):
        self.write("dir/a b.txt", "x\n")
        self.assertEqual([Line("dir/a b.txt", 1, "x")], self.diff().added)

    def test_a_c_quoted_path_is_unquoted(self):
        # git quotes a path holding a double quote, a backslash or a tab even
        # with core.quotePath=false.
        for name in ('q"uote.txt', "back\\slash.txt", "ta\tb.txt",
                     "caf\u00e9 \"x\".txt"):
            with self.subTest(name):
                self.write(name, "x\n")
                self.assertEqual([Line(name, 1, "x")], self.diff().added)
                os.remove(os.path.join(self.repo, name))

    def test_an_added_line_that_looks_like_a_header_is_a_line(self):
        self.write("a.txt", "++ b/other\n-- a/other\n")
        self.assertEqual([Line("a.txt", 1, "++ b/other"),
                          Line("a.txt", 2, "-- a/other")], self.diff().added)

    def test_a_deleted_file_adds_nothing_and_removes_its_lines(self):
        self.write("a.txt", "gone\n")
        self.commit()
        os.remove(os.path.join(self.repo, "a.txt"))
        diff = self.diff()
        self.assertEqual([], diff.added)
        self.assertEqual([Line("a.txt", 1, "gone")], diff.removed)

    def test_lines_of_several_files_are_kept_apart(self):
        self.write("a.txt", "a\n")
        self.write("b.txt", "b1\nb2\n")
        self.assertEqual([Line("a.txt", 1, "a"), Line("b.txt", 1, "b1"),
                          Line("b.txt", 2, "b2")], self.diff().added)

    def test_ranges_group_consecutive_added_lines(self):
        added = [Line("a", 1, ""), Line("a", 2, ""), Line("a", 5, ""),
                 Line("b", 3, "")]
        self.assertEqual({"a": [(1, 2), (5, 1)], "b": [(3, 1)]},
                         unified_diff.ranges(added))


if __name__ == "__main__":
    unittest.main()
