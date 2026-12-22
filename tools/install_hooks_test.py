#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of install-hooks.py. Run: python3 tools/install_hooks_test.py

Each test installs into two temporary git repositories: a client repository
whose build-client.py is a stand-in (its --check-fast fails when a tracked
file contains BAD), and a framework stand-in whose hook runs the real
check-framework.py --staged.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(1, os.path.dirname(os.path.abspath(__file__)))

import framework_base  # noqa: E402

INSTALL = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "install-hooks.py")
# The framework's hook runs the framework check, which the optional
# directory .claude/ holds when it is present; without it the script makes
# no framework hook, so the cases that need one skip.
FRAMEWORK_CHECK = os.path.join(os.path.dirname(os.path.dirname(INSTALL)),
                               ".claude", "tools", "check-framework.py")
needs_framework_check = unittest.skipUnless(
    os.path.isfile(FRAMEWORK_CHECK),
    "this checkout has no framework check, so no framework hook is made")

FAKE_BUILD_CLIENT = """\
import subprocess, sys
assert sys.argv[1:] == ["--check-fast"], sys.argv
files = subprocess.run(["git", "ls-files"], capture_output=True,
                       text=True).stdout.split()
bad = [f for f in files if "BAD" in open(f).read()]
if bad:
    sys.exit("check-fast failed: " + ", ".join(bad))
"""


class HooksBase(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp(prefix="install_hooks_test.")
        self.addCleanup(shutil.rmtree, self.repo)
        self.git("init", "-q")
        self.write("build-client.py", FAKE_BUILD_CLIENT)
        self.hook = os.path.join(self.repo, ".git", "hooks", "pre-commit")
        self.framework = tempfile.mkdtemp(
            prefix="install_hooks_test_framework.")
        self.addCleanup(shutil.rmtree, self.framework)
        self.git("init", "-q", "-b", "linux/test", repo=self.framework)
        self.git("commit", "-q", "--allow-empty", "-m", "base",
                 repo=self.framework)

    def git(self, *args, check=True, repo=None):
        return subprocess.run(
            ["git", "-C", repo or self.repo, "-c", "user.name=test",
             "-c", "user.email=test@example.com"] + list(args),
            check=check, capture_output=True, text=True)

    def write(self, name, text):
        with open(os.path.join(self.repo, name), "w") as f:
            f.write(text)

    def install(self):
        return subprocess.run(
            [sys.executable, INSTALL, "--client-repo", self.repo,
             "--chromium-src", self.framework],
            capture_output=True, text=True)

    def read_hook(self):
        with open(self.hook) as f:
            return f.read()

    def commit(self, name, text, *flags, repo=None):
        path = os.path.join(repo or self.repo, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        self.git("add", name, repo=repo)
        return self.git("commit", "-q", "-m", "test", *flags, check=False,
                        repo=repo)


class InstallHooksTest(HooksBase):
    def test_installed_hook_blocks_a_failing_commit(self):
        self.assertEqual(0, self.install().returncode)
        result = self.commit("a.txt", "BAD\n")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("check-fast failed: a.txt", result.stderr)
        self.assertNotEqual(0, self.git("rev-parse", "-q", "--verify", "HEAD",
                                        check=False).returncode)

    def test_installed_hook_lets_a_clean_commit_through(self):
        self.install()
        self.assertEqual(0, self.commit("a.txt", "good\n").returncode)

    def test_no_verify_skips_the_hook(self):
        self.install()
        self.assertEqual(
            0, self.commit("a.txt", "BAD\n", "--no-verify").returncode)

    def test_a_checkout_without_check_fast_is_refused_saying_why(self):
        # The hook is shared by every worktree, some on older branches.
        self.write("build-client.py", "import sys\nsys.exit(0)\n")
        self.install()
        result = self.commit("a.txt", "good\n")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("no --check-fast", result.stderr)
        self.assertIn("--no-verify", result.stderr)

    def test_installing_twice_leaves_the_client_hooks_as_they_are(self):
        # The framework hook aside: this part holds in a plain clone too.
        msg_hook = os.path.join(os.path.dirname(self.hook), "commit-msg")
        self.assertEqual(0, self.install().returncode)
        hooks = [(self.read_hook(), os.stat(self.hook).st_mtime_ns)]
        with open(msg_hook) as f:
            hooks.append((f.read(), os.stat(msg_hook).st_mtime_ns))
        self.assertEqual(0, self.install().returncode)
        with open(msg_hook) as f:
            again = [(self.read_hook(), os.stat(self.hook).st_mtime_ns),
                     (f.read(), os.stat(msg_hook).st_mtime_ns)]
        self.assertEqual(hooks, again)
        self.assertTrue(os.access(self.hook, os.X_OK))
        self.assertTrue(os.access(msg_hook, os.X_OK))
        self.assertNotIn("installed", self.install().stdout)

    @needs_framework_check
    def test_installing_twice_gives_the_same_hook_and_writes_once(self):
        first = self.install()
        hook, mtime = self.read_hook(), os.stat(self.hook).st_mtime_ns
        second = self.install()
        self.assertEqual((0, 0), (first.returncode, second.returncode))
        self.assertIn("installed", first.stdout)
        self.assertEqual("", second.stdout)
        self.assertEqual(hook, self.read_hook())
        self.assertEqual(mtime, os.stat(self.hook).st_mtime_ns)
        self.assertTrue(os.access(self.hook, os.X_OK))

    def test_an_older_hook_of_ours_is_updated(self):
        self.install()
        current = self.read_hook()
        with open(self.hook, "w") as f:
            f.write(current.replace("exec ", "exec nice "))
        self.assertEqual(0, self.install().returncode)
        self.assertEqual(current, self.read_hook())

    def test_someone_elses_hook_is_left_alone(self):
        os.makedirs(os.path.dirname(self.hook), exist_ok=True)
        with open(self.hook, "w") as f:
            f.write("#!/bin/sh\nexit 0\n")
        result = self.install()
        self.assertNotEqual(0, result.returncode)
        self.assertIn(self.hook, result.stderr)
        self.assertEqual("#!/bin/sh\nexit 0\n", self.read_hook())

    def test_without_the_framework_tools_only_the_client_hook_is_made(self):
        # A plain clone has no .claude/tools/.
        clone = tempfile.mkdtemp(prefix="install_hooks_test_clone.")
        self.addCleanup(shutil.rmtree, clone)
        os.makedirs(os.path.join(clone, "tools"))
        for name in ("install-hooks.py", "framework_base.py"):
            shutil.copy(os.path.join(os.path.dirname(INSTALL), name),
                        os.path.join(clone, "tools"))
        result = subprocess.run(
            [sys.executable, "-B",
             os.path.join(clone, "tools", "install-hooks.py"),
             "--client-repo", self.repo], capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("check-fast", self.read_hook())
        self.assertFalse(os.path.exists(os.path.join(
            self.framework, ".git", "hooks", "pre-commit")))
        self.assertEqual(["installed " + self.hook,
                          "installed " + os.path.join(
                              os.path.dirname(self.hook), "commit-msg")],
                         result.stdout.splitlines()[:2])
        self.assertEqual(1, result.stdout.count("no framework hook"),
                         result.stdout)
        self.assertNotIn(".claude", result.stdout)
        self.assertEqual(3, len(result.stdout.splitlines()), result.stdout)

    @needs_framework_check
    def test_framework_hook_blocks_a_failing_commit_on_a_linux_branch(self):
        self.assertEqual(0, self.install().returncode)
        result = self.commit("components/foo/foo.txt", "text\n",
                             repo=self.framework)
        self.assertNotEqual(0, result.returncode)
        self.assertIn("components/foo/foo.txt: touchpoint: not in",
                      result.stderr)
        self.git("reset", "-q", repo=self.framework)
        result = self.commit("chrome/browser/phinomenon/a.txt", "text\n",
                             repo=self.framework)
        self.assertEqual(0, result.returncode, result.stderr)

    @needs_framework_check
    def test_framework_hook_lets_other_branches_through_and_says_so(self):
        self.install()
        self.git("checkout", "-q", "-b", "main", repo=self.framework)
        result = self.commit("components/foo/foo.txt", "text\n",
                             repo=self.framework)
        self.assertEqual(0, result.returncode)
        # One line: the check was skipped, on which branch, and why.
        lines = [line for line in result.stderr.splitlines()
                 if "skipped" in line]
        self.assertEqual(1, len(lines), result.stderr)
        self.assertIn("'main'", lines[0])
        self.assertIn("linux/*", lines[0])
        self.assertIn("phi-*-linux/*", lines[0])

    @needs_framework_check
    def test_framework_hook_says_so_on_a_detached_head_too(self):
        self.install()
        self.git("checkout", "-q", "--detach", repo=self.framework)
        result = self.commit("components/foo/foo.txt", "text\n",
                             repo=self.framework)
        self.assertEqual(0, result.returncode)
        self.assertIn("skipped", result.stderr)
        self.assertIn("detached", result.stderr)

    @needs_framework_check
    def test_framework_hook_stays_quiet_on_a_checked_branch(self):
        self.install()
        result = self.commit("chrome/browser/phinomenon/a.txt", "text\n",
                             repo=self.framework)
        self.assertEqual(0, result.returncode)
        self.assertNotIn("skipped", result.stderr)

    @needs_framework_check
    def test_framework_hook_checks_the_redo_branches(self):
        # phi-r158-linux/m1 is the redo line's branch; a later base brings
        # phi-<base>-linux/<milestone>.
        self.install()
        for branch in ("phi-r158-linux/m1", "phi-r160-linux/m2"):
            self.git("checkout", "-q", "-B", branch, repo=self.framework)
            result = self.commit("components/foo/foo.txt", "text\n",
                                 repo=self.framework)
            self.assertNotEqual(0, result.returncode, branch)
            self.assertIn("components/foo/foo.txt: touchpoint: not in",
                          result.stderr, branch)
            self.git("reset", "-q", repo=self.framework)

    @needs_framework_check
    def test_framework_hook_checks_the_branch_the_checkout_names(self):
        # The Linux work is the framework's own mainline: the checkout
        # description names it, and commits on it are checked.
        checkout = framework_base.read_checkout()
        if not checkout or not checkout.get("branch"):
            self.skipTest("no checkout description names a branch")
        branch = checkout["branch"]
        self.install()
        self.git("checkout", "-q", "-B", branch, repo=self.framework)
        result = self.commit("components/foo/foo.txt", "text\n",
                             repo=self.framework)
        self.assertNotEqual(0, result.returncode, result.stderr)
        self.assertIn("components/foo/foo.txt: touchpoint: not in",
                      result.stderr)
        self.assertNotIn("skipped", result.stderr)

    @needs_framework_check
    def test_framework_hook_skips_near_misses_of_the_named_branch(self):
        checkout = framework_base.read_checkout()
        if not checkout or not checkout.get("branch"):
            self.skipTest("no checkout description names a branch")
        branch = checkout["branch"]
        self.install()
        for other in (branch + "-x", "x" + branch, branch + "/y"):
            self.git("checkout", "-q", "-B", other, repo=self.framework)
            result = self.commit("components/foo/foo.txt", "text\n",
                                 repo=self.framework)
            self.assertEqual(0, result.returncode, other)
            lines = [line for line in result.stderr.splitlines()
                     if "skipped" in line]
            self.assertEqual(1, len(lines), result.stderr)
            self.assertIn("'%s'" % other, lines[0])
            self.assertIn(branch, lines[0])
            self.git("reset", "-q", "--hard", "HEAD~1", repo=self.framework)

    @needs_framework_check
    def test_framework_hook_does_not_check_look_alike_branches(self):
        self.install()
        for branch in ("phi-r158-linuxish/m1", "xphi-r158-linux/m1",
                       "phi-linux", "linuxish"):
            self.git("checkout", "-q", "-B", branch, repo=self.framework)
            result = self.commit("components/foo/foo.txt", "text\n",
                                 repo=self.framework)
            self.assertEqual(0, result.returncode, branch)
            self.assertIn("skipped", result.stderr, branch)
            self.git("reset", "-q", "--hard", "HEAD~1", repo=self.framework)

    @needs_framework_check
    def test_framework_hook_without_its_script_is_refused_saying_why(self):
        # The hook names check-framework.py by absolute path, e.g. in a
        # worktree that has since been removed.
        self.install()
        hook = os.path.join(self.framework, ".git", "hooks", "pre-commit")
        with open(hook) as f:
            text = f.read()
        with open(hook, "w") as f:
            f.write(text.replace("script=", "script=/gone", 1))
        result = self.commit("chrome/browser/phinomenon/a.txt", "text\n",
                             repo=self.framework)
        self.assertNotEqual(0, result.returncode)
        self.assertIn("/gone", result.stderr)
        self.assertIn("install-hooks.py", result.stderr)
        self.assertIn("--no-verify", result.stderr)

    @needs_framework_check
    def test_installing_twice_writes_the_framework_hook_once(self):
        self.assertIn(self.framework, self.install().stdout)
        self.assertEqual("", self.install().stdout)

    @needs_framework_check
    def test_a_hook_naming_the_tool_by_its_old_name_is_replaced(self):
        # Until 2026-11-20 the tool was tools/check-fork.py.
        self.install()
        hook = os.path.join(self.framework, ".git", "hooks", "pre-commit")
        with open(hook) as f:
            current = f.read()
        self.assertIn("script=%s\n" % FRAMEWORK_CHECK, current)
        with open(hook, "w") as f:
            f.write(current.replace("check-framework.py", "check-fork.py"))
        self.assertIn(hook, self.install().stdout)
        with open(hook) as f:
            self.assertEqual(current, f.read())


class CommitMessageHookTest(HooksBase):
    """The client's commit-msg hook runs the message check
    .claude/tools/check_public_text.py --message when that file is
    present."""

    GUARD = """\
import sys
assert sys.argv[1] == "--message", sys.argv
if "BAD" in open(sys.argv[2]).read():
    sys.exit("message check failed")
"""

    def setUp(self):
        super().setUp()
        self.msg_hook = os.path.join(self.repo, ".git", "hooks", "commit-msg")

    def commit_with_message(self, message):
        self.write("a.txt", str(len(message)))
        self.git("add", "a.txt")
        return self.git("commit", "-q", "-m", message, check=False)

    def test_a_bad_message_is_refused_when_the_check_is_there(self):
        os.makedirs(os.path.join(self.repo, ".claude", "tools"))
        self.write(".claude/tools/check_public_text.py", self.GUARD)
        self.assertEqual(0, self.install().returncode)
        result = self.commit_with_message("BAD title")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("message check failed", result.stderr)
        self.assertEqual(0, self.commit_with_message("good title").returncode)

    def test_without_the_check_every_message_goes_through(self):
        self.assertEqual(0, self.install().returncode)
        self.assertTrue(os.access(self.msg_hook, os.X_OK))
        self.assertEqual(0, self.commit_with_message("BAD title").returncode)

    def test_someone_elses_commit_msg_hook_is_left_alone(self):
        os.makedirs(os.path.dirname(self.msg_hook), exist_ok=True)
        with open(self.msg_hook, "w") as f:
            f.write("#!/bin/sh\nexit 0\n")
        result = self.install()
        self.assertNotEqual(0, result.returncode)
        self.assertIn(self.msg_hook, result.stderr)
        with open(self.msg_hook) as f:
            self.assertEqual("#!/bin/sh\nexit 0\n", f.read())


if __name__ == "__main__":
    unittest.main()
