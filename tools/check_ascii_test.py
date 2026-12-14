#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of check_ascii.py. Run: python3 tools/check_ascii_test.py

Each test builds a small git repository in a temporary directory (the client
repository, or one standing in for the framework) and runs the script as a
command.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS_DIR)

import framework_base  # noqa: E402

EM_DASH = "\u2014"


class RepoTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="check_ascii_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.repo = os.path.join(self.dir, "repo")
        os.makedirs(self.repo)
        self.git("init", "-q", "-b", "main")

    def git(self, *args):
        return subprocess.run(
            ["git", "-C", self.repo, "-c", "user.name=test",
             "-c", "user.email=test@example.com"] + list(args),
            check=True, capture_output=True, text=True).stdout.strip()

    def write(self, name, text):
        path = os.path.join(self.repo, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def commit(self, message="change"):
        self.git("add", "-A", "-f")
        self.git("commit", "-q", "--allow-empty", "-m", message)

    def run_script(self, *args):
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "check_ascii.py")]
            + list(args), capture_output=True, text=True)


class ClientModeTest(RepoTest):
    def check(self):
        return self.run_script("client", "--repo", self.repo)

    def test_reports_file_line_and_character(self):
        self.write("client/a.cc", "int a;\n// one " + EM_DASH + " two\n")
        self.commit()

        result = self.check()

        self.assertEqual(1, result.returncode)
        self.assertIn("client/a.cc:2:8: non-ASCII character U+2014",
                      result.stdout)

    def test_skips_node_modules_dist_and_lock_files(self):
        self.write("ui/node_modules/pkg/index.js", EM_DASH + "\n")
        self.write("ui/dist/index.js", EM_DASH + "\n")
        self.write("ui/package-lock.json", '{"a": "' + EM_DASH + '"}\n')
        self.write("client/a.cc", "int a;\n")
        self.commit()

        result = self.check()

        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_skips_the_copied_skill_directory(self):
        # A copy of the Windows skill, not reformatted (LINUX-CHANGES.md).
        self.write("tools/phi-browser-skill/SKILL.md", EM_DASH + "\n")
        self.write("client/a.cc", "int a;\n")
        self.commit()

        result = self.check()

        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_skips_binary_files(self):
        with open(os.path.join(self.repo, "icon.png"), "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n\x00\x00\xff\xfe")
        self.commit()

        result = self.check()

        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_skips_a_tracked_file_deleted_from_the_work_tree(self):
        self.write("gone.txt", "a\n")
        self.commit()
        os.remove(os.path.join(self.repo, "gone.txt"))

        result = self.check()

        self.assertEqual((0, "", ""),
                         (result.returncode, result.stdout, result.stderr))

    def test_skips_a_submodule_which_is_another_repository(self):
        sub = os.path.join(self.dir, "sub")
        os.makedirs(sub)
        subprocess.run(["git", "-C", sub, "init", "-q", "-b", "main"],
                       check=True)
        with open(os.path.join(sub, "a.txt"), "w", encoding="utf-8") as f:
            f.write("Not %s here.\n" % EM_DASH)
        subprocess.run(["git", "-C", sub, "add", "-A"], check=True)
        subprocess.run(["git", "-C", sub, "-c", "user.name=t", "-c",
                        "user.email=t@example.com", "commit", "-q", "-m", "x"],
                       check=True)
        self.git("-c", "protocol.file.allow=always", "submodule", "add",
                 sub, "core")
        self.commit()

        result = self.check()

        self.assertEqual((0, "", ""),
                         (result.returncode, result.stdout, result.stderr))

    def test_failure_ends_with_how_to_fix(self):
        self.write("a.txt", EM_DASH + "\n")
        self.commit()

        self.assertIn("replace each with ASCII", self.check().stderr)

    def test_counts_lines_by_newline_only(self):
        # A form feed is not a line break for editors or compilers.
        self.write("a.py", "a = 1\f\nb = '" + EM_DASH + "'\n")
        self.commit()

        self.assertIn("a.py:2:6:", self.check().stdout)


class FrameworkModeTest(RepoTest):
    """The repository stands in for the framework; phi-r156 is its base."""

    UPSTREAM = ("// Upstream says: one " + EM_DASH + " two.\n"
                "int upstream = 1;\n")

    def setUp(self):
        super().setUp()
        self.write("chrome/upstream.cc", self.UPSTREAM)
        self.commit("upstream")
        self.git("branch", "phi-r156")
        self.lock = os.path.join(self.dir, "framework.lock")
        framework_base.write_lock_pair(self.lock, {
            "kind": "local-checkout", "chromium_src": self.repo,
            "framework_base": "phi-r156"})

    def check(self, *args):
        return self.run_script("framework", "--lock", self.lock, *args)

    def test_reports_a_non_ascii_character_on_a_new_line(self):
        self.write("chrome/phi.cc", "int a;\nint b;  // a " + EM_DASH + "\n")
        self.commit()

        result = self.check()

        self.assertEqual(1, result.returncode)
        self.assertEqual(
            "chrome/phi.cc:2:14: non-ASCII character U+2014 EM DASH\n",
            result.stdout)

    def test_passes_upstream_lines_left_alone(self):
        self.write("chrome/upstream.cc", self.UPSTREAM + "int linux = 2;\n")
        self.commit()

        self.assertEqual((0, ""), self.result_of(self.check()))

    def test_passes_a_line_moved_under_a_guard(self):
        self.write("chrome/upstream.cc",
                   "#if BUILDFLAG(IS_LINUX)\n  " + self.UPSTREAM + "#endif\n")
        self.commit()

        self.assertEqual((0, ""), self.result_of(self.check()))

    def test_passes_a_comment_rewrapped_around_the_character(self):
        self.write("chrome/upstream.cc",
                   "// Upstream says: one\n// " + EM_DASH + " two.\n"
                   "int upstream = 1;\n")
        self.commit()

        self.assertEqual((0, ""), self.result_of(self.check()))

    def test_passes_a_new_line_that_joins_two_removed_lines(self):
        # As on linux/m1: "so this pass --" / "// which sets" became
        # "// -- which sets".
        self.write("chrome/upstream.cc",
                   "// Upstream\n// says: one " + EM_DASH + " two.\n"
                   "int upstream = 1;\n")
        self.commit("upstream rewrapped")
        self.git("branch", "-f", "phi-r156")
        self.write("chrome/upstream.cc",
                   "// Upstream says: one " + EM_DASH + "\n// two.\n"
                   "int upstream = 1;\n")
        self.commit()

        self.assertEqual((0, ""), self.result_of(self.check()))

    def test_passes_a_line_moved_to_another_file(self):
        self.write("chrome/upstream.cc", "int upstream = 1;\n")
        self.write("chrome/phinomenon/moved.cc", self.UPSTREAM)
        self.commit()

        self.assertEqual((0, ""), self.result_of(self.check()))

    def test_reports_a_character_added_to_a_moved_line(self):
        self.write("chrome/upstream.cc", "#if 1\n  " + self.UPSTREAM.replace(
            "two.", "two " + EM_DASH + " three.") + "#endif\n")
        self.commit()

        result = self.check()

        self.assertEqual(1, result.returncode)
        self.assertIn("chrome/upstream.cc:2:", result.stdout)

    def test_reports_a_new_line_that_looks_like_a_diff_header(self):
        self.write("notes.txt", "a\n++ b " + EM_DASH + "\n")
        self.commit()

        self.assertEqual(
            "notes.txt:2:6: non-ASCII character U+2014 EM DASH\n",
            self.check().stdout)

    def test_reports_a_new_line_of_non_breaking_spaces(self):
        self.write("chrome/upstream.cc", self.UPSTREAM + "\u00a0\u00a0\n")
        self.commit()

        self.assertEqual(
            (1, "chrome/upstream.cc:3:1: non-ASCII character U+00A0 "
                "NO-BREAK SPACE\n"
                "chrome/upstream.cc:3:2: non-ASCII character U+00A0 "
                "NO-BREAK SPACE\n"),
            self.result_of(self.check()))

    def test_reports_a_non_breaking_space_added_to_a_moved_line(self):
        self.write("chrome/upstream.cc", "// Upstream says: one " + EM_DASH +
                   " two.\n  int upstream = 1;\u00a0\n")
        self.commit()

        self.assertEqual(
            (1, "chrome/upstream.cc:2:20: non-ASCII character U+00A0 "
                "NO-BREAK SPACE\n"),
            self.result_of(self.check()))

    def test_reports_a_line_that_is_only_part_of_a_removed_word(self):
        self.write("chrome/upstream.cc", "int upstream = 1;\n")
        self.write("chrome/phi.cc", "// ne " + EM_DASH + " tw\n")
        self.commit()

        self.assertEqual(1, self.check().returncode)

    def test_reports_a_quoted_path_under_its_own_name(self):
        # git C-quotes a path holding a double quote: +++ "b/chrome/q\"a.txt".
        self.write("chrome/a.txt", "fine\n")
        self.write('chrome/q"a.txt', "x " + EM_DASH + "\n")
        self.commit()

        self.assertEqual(
            (1, 'chrome/q"a.txt:1:3: non-ASCII character U+2014 EM DASH\n'),
            self.result_of(self.check()))

    def test_cached_checks_the_index_instead_of_head(self):
        self.write("chrome/phi.cc", "// " + EM_DASH + "\n")
        self.git("add", "chrome/phi.cc")

        self.assertEqual((0, ""), self.result_of(self.check()))
        self.assertEqual(
            (1, "chrome/phi.cc:1:4: non-ASCII character U+2014 EM DASH\n"),
            self.result_of(self.check("--cached")))

    def test_a_lock_without_a_base_fails_and_says_so(self):
        framework_base.write_lock_pair(self.lock, {
            "kind": "local-checkout", "chromium_src": self.repo})

        result = self.check()

        self.assertEqual(1, result.returncode)
        self.assertTrue(result.stderr.startswith(
            'check_ascii: .claude/framework-checkout.json has no '
            '"framework_base"'),
            result.stderr)

    @staticmethod
    def result_of(result):
        return result.returncode, result.stdout


if __name__ == "__main__":
    unittest.main()
