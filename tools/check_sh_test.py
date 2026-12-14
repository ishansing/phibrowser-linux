#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of tools/check_sh.py. Run: python3 tools/check_sh_test.py

The lookups run against stand-in tools in temporary directories; the
findings are the real shellcheck's, found the way the step finds it.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

sys.dont_write_bytecode = True
TOOLS = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
import check_sh  # noqa: E402
import make_package  # noqa: E402

# A stand-in shellcheck that says which copy ran.
STAND_IN = "#!/bin/sh\necho 'stand-in: %s'\n"
CLEAN = "#!/bin/bash\necho \"$1\"\n"
PLANTED = "#!/bin/bash\necho $1\n"  # SC2086


class TempDirTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="check_sh_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, text, mode=0o644):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, mode)
        return path

    def tool(self, name, label):
        return self.write(name, STAND_IN % label, 0o755)


class FindTest(TempDirTest):
    """Where the tool is looked for, in order."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "ws", "client")
        os.makedirs(self.repo)
        self.workspace = self.tool("ws/tools/bin/shellcheck", "workspace")
        self.on_path = self.tool("bin/shellcheck", "path")
        self.named = self.tool("named/sc", "variable")
        self.path = os.path.dirname(self.on_path)

    def find(self, **env):
        return check_sh.find_shellcheck(self.repo, env)

    def test_the_variable_names_the_tool(self):
        self.assertEqual(self.named, self.find(PHI_SHELLCHECK=self.named,
                                               PATH=self.path))

    def test_the_path_is_the_next_place(self):
        self.assertEqual(self.on_path, self.find(PATH=self.path))

    def test_the_workspace_copy_beside_the_checkout_is_the_last(self):
        self.assertEqual(os.path.realpath(self.workspace),
                         os.path.realpath(self.find(PATH="")))

    def test_a_worktree_reaches_the_same_copy(self):
        self.repo = os.path.join(self.dir, "ws", "wt-x")
        os.makedirs(self.repo)
        self.assertEqual(os.path.realpath(self.workspace),
                         os.path.realpath(self.find(PATH="")))

    def test_nothing_found_is_none(self):
        os.remove(self.workspace)
        self.assertIsNone(self.find(PATH=""))

    def test_a_variable_naming_no_tool_is_not_passed_over(self):
        self.assertEqual(os.path.join(self.dir, "none"),
                         self.find(PHI_SHELLCHECK=os.path.join(self.dir,
                                                               "none"),
                                   PATH=self.path))


class CheckTest(TempDirTest):
    """The step on a small git repository."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        os.makedirs(self.repo)
        subprocess.run(["git", "init", "-q", self.repo], check=True)
        # The real tool, however the machine offers it.
        self.tool_path = check_sh.find_shellcheck(REPO_DIR, os.environ)
        self.assertTrue(self.tool_path, "no shellcheck: the tests need it "
                        "(see tools/check_sh.py for the places)")
        self.env = {"PHI_SHELLCHECK": self.tool_path}

    def add(self, name, text):
        self.write("repo/" + name, text)
        subprocess.run(["git", "-C", self.repo, "add", "-A"], check=True)

    def check(self, **kwargs):
        with unittest.mock.patch.object(
                check_sh, "launcher_texts", return_value={}):
            return check_sh.check(self.repo, self.env, **kwargs)

    def test_clean_scripts_pass_quietly(self):
        self.add("tools/a.sh", CLEAN)
        self.assertEqual((0, ""), self.check())

    def test_a_planted_finding_fails_with_the_tools_output(self):
        self.add("tools/a.sh", CLEAN)
        self.add("tools/b.sh", PLANTED)
        status, out = self.check()
        self.assertNotEqual(0, status)
        self.assertIn("tools/b.sh:2", out)
        self.assertIn("SC2086", out)
        self.assertNotIn("tools/a.sh", out)

    def test_only_tracked_sh_files_are_checked(self):
        self.add("tools/a.sh", CLEAN)
        self.write("repo/tools/untracked.sh", PLANTED)
        self.write("repo/tools/notes.txt", PLANTED)
        self.assertEqual((0, ""), self.check())

    def test_the_launcher_template_is_checked_as_sh(self):
        self.add("tools/phi-browser.sh.in", "#!/bin/sh\nset -- $(echo a b)\n")
        status, out = self.check()
        self.assertNotEqual(0, status)
        self.assertIn("tools/phi-browser.sh.in:2", out)
        self.assertIn("SC2046", out)

    def test_a_finding_in_a_generated_launcher_names_the_channel(self):
        self.add("tools/a.sh", CLEAN)
        with unittest.mock.patch.object(
                check_sh, "launcher_texts",
                return_value={"canary": CLEAN,
                              "release": "#!/bin/sh\necho $1\n"}):
            status, out = check_sh.check(self.repo, self.env)
        self.assertNotEqual(0, status)
        self.assertIn("launcher (release):2", out)
        self.assertNotIn("launcher (canary)", out)
        self.assertNotIn(self.dir, out)

    def test_no_tool_fails_and_names_the_places(self):
        self.add("tools/a.sh", CLEAN)
        with unittest.mock.patch.object(
                check_sh, "launcher_texts", return_value={}):
            status, out = check_sh.check(self.repo, {"PATH": ""})
        self.assertNotEqual(0, status)
        self.assertIn("no shellcheck", out)
        self.assertIn("PHI_SHELLCHECK", out)
        self.assertIn("PATH", out)
        self.assertIn(os.path.join(os.path.dirname(self.repo), "tools", "bin",
                                   "shellcheck"), out)

    def test_a_variable_naming_no_tool_fails_naming_it(self):
        self.env = {"PHI_SHELLCHECK": os.path.join(self.dir, "none")}
        status, out = self.check()
        self.assertNotEqual(0, status)
        self.assertIn(os.path.join(self.dir, "none"), out)


class ShippedScriptsTest(unittest.TestCase):
    """The scripts of this repository are clean, launchers included."""

    def test_the_launcher_is_generated_for_every_channel(self):
        self.assertEqual(set(make_package.LAUNCHER_NOTES),
                         set(check_sh.launcher_texts()))

    def test_every_script_we_ship_is_clean(self):
        status, out = check_sh.check(REPO_DIR, os.environ)
        self.assertEqual((0, ""), (status, out))


if __name__ == "__main__":
    unittest.main()
