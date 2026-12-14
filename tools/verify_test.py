#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of verify.py. Run: python3 tools/verify_test.py

No X server and no browser: the map checks read feature maps written to a
temporary directory (and the committed one), and the runner tests drive
features that stop before anything is started.
"""

import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

import framework_base
import verify
import verify_driver

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
EXAMPLES_DIR = os.path.join(os.path.dirname(verify.FEATURES_DIR), "examples",
                            "m1")
# The scenario map and the driver's examples are in the optional directory
# .claude/: the cases that read them skip without it.
NO_MAP = "no scenario map (.claude/ is not in this checkout)"
# verify.py refuses without a checkout of the framework's source, and so
# does the driver it starts for each feature: the cases that need the
# driver to run a feature, or the command itself, skip in a plain clone (no
# checkout description), with that refusal as the reason. A description
# that cannot be used fails them.
try:
    PLAIN_CLONE = framework_base.read_checkout(verify.LOCK) is None
except framework_base.FrameworkBaseError:
    PLAIN_CLONE = False
needs_source = unittest.skipIf(
    PLAIN_CLONE, framework_base.needs_framework_source("tools/verify.py"))

README = """# Map

## Features

- [Good](./good.md) is fine.

## Core set

- `good`

## Run everything when these change

- `client:tools/verify*.py`
"""

FEATURE = """# Good

What it is.

## Mac baseline

- `SM:1-2` something.

## Expectations

- **E1** Mac: `SM:1-2`. One window.
- **E2** Linux-differs: Ctrl instead of Cmd.
- **E3** Mac: `SM:3`. Exit code 0.

## How to get to it (user POV)

- Start it.

## Depends on

- `client:client/**`

## Driving it on x64 (X11)

Status: run 2026-11-20.

## Driving it in the arm64 Wayland VM

Status: not run.

## Gotchas

- None.
"""

DRIVE = '''def drive(s):
    with s.step("E1", "one window"):
        pass
    with s.step("E2", "quits"):
        pass
    with s.step("E3", "exit code"):
        pass
'''


class LogDirTest(unittest.TestCase):
    """Two runs that start in the same second in one log root must each get
    a directory of their own (both once picked the same "-2" suffix and
    one died with FileExistsError)."""

    def test_concurrent_creators_get_distinct_directories(self):
        import threading
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        made, errors = [], []
        gate = threading.Barrier(8)

        def make():
            try:
                gate.wait()
                made.append(verify.make_log_dir(root, "20261125-120000", "f"))
            except Exception as error:  # pylint: disable=broad-except
                errors.append(error)
        threads = [threading.Thread(target=make) for _ in range(8)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(errors, [])
        self.assertEqual(len(set(made)), 8)
        self.assertTrue(all(os.path.isdir(d) for d in made))

    def test_first_directory_has_no_suffix(self):
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        self.assertEqual(os.path.basename(
            verify.make_log_dir(root, "20261125-120000", "f")),
            "20261125-120000-f")


    def test_a_relative_root_with_dotdot_gives_the_absolute_directory(self):
        # The run's HOME and user data directory live under this path; a
        # ".." in it made Chromium fall back to HOME for downloads.
        base = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, base, True)
        os.makedirs(os.path.join(base, "a", "b"))
        old = os.getcwd()
        self.addCleanup(os.chdir, old)
        os.chdir(os.path.join(base, "a", "b"))
        made = verify.make_log_dir("../../logs", "20261126-120000", "f")
        self.assertEqual(
            made, os.path.join(base, "logs", "20261126-120000-f"))
        self.assertNotIn("..", made.split(os.sep))

    def test_a_symlinked_root_is_resolved(self):
        base = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, base, True)
        os.makedirs(os.path.join(base, "real"))
        os.symlink(os.path.join(base, "real"), os.path.join(base, "link"))
        made = verify.make_log_dir(os.path.join(base, "link", "x"),
                                   "20261126-120000", "f")
        self.assertEqual(
            made, os.path.join(base, "real", "x", "20261126-120000-f"))


class MapTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.write("README.md", README)
        self.write("good.md", FEATURE)
        self.write("good.py", DRIVE)

    def write(self, name, text):
        with open(os.path.join(self.dir, name), "w", encoding="utf-8") as f:
            f.write(text)

    def problems(self):
        return verify.map_problems(self.dir)

    def test_a_complete_map_has_no_problem(self):
        self.assertEqual([], self.problems())

    @unittest.skipUnless(os.path.isdir(verify.FEATURES_DIR), NO_MAP)
    def test_the_committed_map_has_no_problem(self):
        # Fourteen features so far; the core set is empty until the user
        # agrees to a feature in it.
        self.assertEqual([], verify.map_problems(verify.FEATURES_DIR))
        self.assertEqual(
            ["about-window", "access-start", "address-bar", "agent-capture",
             "agent-channel",
             "agent-control", "agent-cursor", "agent-handoff",
             "agent-keyboard", "agent-layout", "agent-notify",
             "agent-read-article",
             "agent-skill",
             "agent-space-data", "agent-space-edit",
             "agent-user-space",
             "app-menu", "archived-tabs", "auto-archive", "bookmark-tabs",
             "chromium-dialogs",
             "context-menus", "context-menus-overflow", "data-core-mount",
             "data-core-restart",
             "data-core-upgrade",
             "default-browser",
             "desktop-identity",
             "download-toasts",
             "downloads", "downloads-page", "extension-icons",
             "extension-lifecycle",
             "extension-presses", "extensions", "external-open",
             "feedback",
             "first-visit-focus",
             "history-page", "hosted-frame", "incognito-space",
             "incognito-window", "layout-balanced", "layout-default",
             "layout-entries", "logs",
             "multi-window",
             "new-tab-position",
             "omnibox",
             "onboarding", "onboarding-decline",
             "onboarding-scale", "onboarding-scale-small",
             "onboarding-slow-sign-in", "open-source-build", "overlay-dialogs",
             "overlay-host", "overlay-menus", "overlay-store", "page-frame",
             "peek",
             "pinned-icons", "pinned-keep-loaded", "pinned-tab-scope",
             "pinned-tabs", "posthog-oobe", "posthog-upload",
             "profiles", "quit-confirm", "reader-channel",
             "reader-view",
             "restore-discard", "session-restore",
             "settings-advanced",
             "settings-appearance",
             "settings-follow-store", "settings-spaces",
             "settings-spaces-delete",
             "settings-spaces-look", "settings-spaces-new",
             "settings-spaces-profile",
             "settings-spaces-rename",
             "settings-sync-status",
             "settings-window",
             "sidebar-footer", "sidebar-look", "sidebar-toggle", "site-info",
             "space-instances", "space-mismatch", "space-profiles",
             "space-strip", "split-view",
             "sync-join-approval",
             "sync-pairing-choices",
             "sync-remove-device",
             "sync-setup-first-device",
             "sync-start-over",
             "tab-archive-setting",
             "tab-groups",
             "tab-groups-links",
             "tab-groups-overview", "tab-row", "tab-search",
             "token-keyring",
             "url-rules", "window-state"],
            verify.features(verify.FEATURES_DIR))
        self.assertEqual(
            [], verify.verify_scope.load_map(verify.FEATURES_DIR).core)

    @unittest.skipUnless(os.path.isdir(EXAMPLES_DIR), NO_MAP)
    def test_the_examples_are_a_demonstration_not_a_map(self):
        # They keep the shape the runner needs, each file says at its top
        # what it is, and the map check refuses exactly their expectations
        # that never had a requirement behind them.
        self.assertEqual(["launch-quit", "new-tab-address",
                          "restart-window-count"],
                         verify.features(EXAMPLES_DIR))
        for name in sorted(os.listdir(EXAMPLES_DIR)):
            path = os.path.join(EXAMPLES_DIR, name)
            if os.path.isfile(path):
                with open(path, encoding="utf-8") as f:
                    self.assertIn("NOT requirements",
                                  "".join(f.readlines()[:8]), name)
        problems = verify.map_problems(EXAMPLES_DIR)
        self.assertEqual(7, len(problems), problems)
        for problem in problems:
            self.assertIn("No-reference", problem)

    def test_a_feature_missing_from_the_index(self):
        self.write("extra.md", FEATURE)
        self.write("extra.py", DRIVE)
        self.assertIn("README.md: extra.md is not in the Features list",
                      self.problems())

    def test_an_index_entry_without_a_file(self):
        self.write("README.md", README.replace(
            "- [Good]", "- [Gone](./gone.md)\n- [Good]"))
        self.assertIn("README.md: the Features list names gone.md, which "
                      "does not exist", self.problems())

    def test_a_feature_without_a_drive_file(self):
        os.remove(os.path.join(self.dir, "good.py"))
        self.assertIn("good.md: no good.py to drive it", self.problems())

    def test_a_missing_section(self):
        self.write("good.md", FEATURE.replace("## Mac baseline", "## Mac"))
        self.assertIn('good.md: no "## Mac baseline" section',
                      self.problems())

    def test_an_expectation_without_a_reference_tag(self):
        self.write("good.md", FEATURE.replace("**E3** Mac: `SM:3`.",
                                              "**E3**"))
        self.assertIn("good.md: E3 is not tagged Mac: or Linux-differs:",
                      self.problems())

    def test_no_reference_is_not_an_expectation_tag(self):
        self.write("good.md", FEATURE.replace("**E3** Mac: `SM:3`.",
                                              "**E3** No-reference:"))
        self.assertEqual(
            ["good.md: E3 is tagged No-reference: an expectation is written "
             "only for a confirmed requirement"], self.problems())

    def test_an_expectation_the_drive_file_does_not_check(self):
        self.write("good.py", DRIVE.replace('"E3"', '"E4"'))
        problems = self.problems()
        self.assertIn("good.py: no step for the expectation E3", problems)
        self.assertIn("good.py: the step E4 is not an expectation of "
                      "good.md", problems)

    def test_ids_need_not_be_consecutive_or_in_file_order(self):
        # Two tickets that add steps to one feature at once are given a
        # range of ids each (features/README.md): E9, E1, E20 is a map.
        self.write("good.md", FEATURE.replace("**E1**", "**E9**").replace(
            "**E3**", "**E1**").replace("**E2**", "**E20**"))
        self.write("good.py", DRIVE.replace('"E1"', '"E9"').replace(
            '"E3"', '"E1"').replace('"E2"', '"E20"'))
        self.assertEqual([], self.problems())

    def test_an_id_used_twice_in_a_drive_file_is_a_problem(self):
        self.write("good.py", DRIVE + (
            '    with s.step("E2", "again"):\n        pass\n'))
        self.assertEqual(
            ["good.py: the step E2 is in the drive file twice"],
            self.problems())

    def test_an_id_used_twice_in_a_feature_file_is_a_problem(self):
        self.write("good.md", FEATURE.replace("- **E3**", "- **E2**"))
        self.assertIn("good.md: the expectation E2 is listed twice",
                      self.problems())

    def test_a_drive_section_without_a_status(self):
        self.write("good.md", FEATURE.replace("Status: not run.", "Later."))
        self.assertIn('good.md: "## Driving it in the arm64 Wayland VM" has '
                      'no "Status:" line', self.problems())

    def test_a_bad_core_set(self):
        self.write("README.md", README.replace("`good`", "`gone`"))
        self.assertTrue(any("core set" in p for p in self.problems()))


class RunTest(unittest.TestCase):
    """verify.py run with features that end before a display is started."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.features = os.path.join(self.dir, "features")
        os.makedirs(self.features)
        self.chrome = os.path.join(self.dir, "chrome")
        with open(self.chrome, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n")
        os.chmod(self.chrome, 0o755)
        with open(os.path.join(self.dir, "libphi_client.so"), "w",
                  encoding="utf-8"):
            pass

    def feature(self, name, text):
        with open(os.path.join(self.features, name + ".py"), "w",
                  encoding="utf-8") as f:
            f.write(text)

    def run_features(self, *names, grace=60):
        return verify.run_features(
            list(names), features_dir=self.features, chrome=self.chrome,
            log_root=os.path.join(self.dir, "logs"), timeout=20,
            grace=grace, out=open(os.devnull, "w", encoding="utf-8"))

    def result(self, log_dir):
        with open(os.path.join(log_dir, "result.json"),
                  encoding="utf-8") as f:
            return json.load(f)

    def test_an_unknown_feature_is_blocked(self):
        code, runs = self.run_features("nope")
        self.assertEqual(2, code)
        self.assertEqual("blocked", runs[0].result)

    @needs_source
    def test_a_drive_file_that_does_not_load_is_blocked(self):
        self.feature("broken", "def drive(s:\n")
        code, runs = self.run_features("broken")
        self.assertEqual(2, code)
        self.assertIn("SyntaxError", self.result(runs[0].log_dir)["error"])

    @needs_source
    def test_a_missing_tool_is_blocked_before_anything_starts(self):
        self.feature("fine", "def drive(s):\n    pass\n")
        saved = os.environ["PATH"]
        os.environ["PATH"] = self.dir
        try:
            code, runs = self.run_features("fine")
        finally:
            os.environ["PATH"] = saved
        self.assertEqual(2, code)
        self.assertIn("Xvfb is not on PATH",
                      self.result(runs[0].log_dir)["error"])

    @needs_source
    def test_a_driver_that_hangs_is_killed_and_recorded_as_failed(self):
        # Stopped, so its own watchdog cannot run either.
        pid_file = os.path.join(self.dir, "pid")
        self.feature("stuck", "import os, signal, subprocess\n"
                     "p = subprocess.Popen(['sleep', '600'])\n"
                     "open(%r, 'w').write(str(p.pid))\n"
                     "os.kill(os.getpid(), signal.SIGSTOP)\n" % pid_file)
        self.feature("fine", "def drive(s:\n")
        start = time.monotonic()
        code, runs = self.run_features("stuck", "fine", grace=-18)
        self.assertLess(time.monotonic() - start, 15)
        self.assertEqual(1, code)
        self.assertEqual(["fail", "blocked"], [r.result for r in runs])
        result = self.result(runs[0].log_dir)
        self.assertEqual("fail", result["result"])
        self.assertIn("killed by the runner", result["error"])
        self.assertEqual([], verify_driver.strays(runs[0].run_id))
        with open(pid_file, encoding="utf-8") as f:
            self.assertFalse(os.path.exists("/proc/%s/cmdline" % f.read()))

    def run_without_timeout(self, name, grace):
        # DEFAULT_TIMEOUT is patched in this process only: the parent's
        # outer limit without --timeout becomes DEFAULT_TIMEOUT * 5 = 5 s.
        saved = verify.DEFAULT_TIMEOUT
        verify.DEFAULT_TIMEOUT = 1
        try:
            return verify.run_features(
                [name], features_dir=self.features, chrome=self.chrome,
                log_root=os.path.join(self.dir, "logs"), timeout=None,
                grace=grace, out=open(os.devnull, "w", encoding="utf-8"))
        finally:
            verify.DEFAULT_TIMEOUT = saved

    @needs_source
    def test_a_declared_timeout_above_the_outer_limit_is_not_cut_at_it(self):
        self.feature("long", "TIMEOUT = 8\nimport time\ntime.sleep(6)\n")
        code, runs = self.run_without_timeout("long", grace=0)
        # Not killed at 5 s: the driver itself ended (no drive function).
        self.assertNotIn("killed by the runner",
                         self.result(runs[0].log_dir).get("error", ""))

    @needs_source
    def test_a_declared_timeout_is_the_outer_limit_plus_the_grace(self):
        self.feature("long", "TIMEOUT = 8\nimport os, signal\n"
                     "os.kill(os.getpid(), signal.SIGSTOP)\n")
        start = time.monotonic()
        code, runs = self.run_without_timeout("long", grace=-5)
        self.assertLess(time.monotonic() - start, 7)
        self.assertIn("did not finish in 3s",
                      self.result(runs[0].log_dir)["error"])

    @needs_source
    def test_no_declaration_or_a_small_one_keeps_the_old_outer_limit(self):
        for name, head in (("none", ""), ("small", "TIMEOUT = 3\n")):
            self.feature(name, head + "import os, signal\n"
                         "os.kill(os.getpid(), signal.SIGSTOP)\n")
            code, runs = self.run_without_timeout(name, grace=-2)
            self.assertIn("did not finish in 3s",
                          self.result(runs[0].log_dir)["error"], name)

    @needs_source
    def test_the_timeout_switch_still_wins_over_a_declaration(self):
        self.feature("long", "TIMEOUT = 8\nimport os, signal\n"
                     "os.kill(os.getpid(), signal.SIGSTOP)\n")
        code, runs = self.run_features("long", grace=-18)
        self.assertIn("did not finish in 2s",
                      self.result(runs[0].log_dir)["error"])

    @needs_source
    def test_stopping_the_runner_stops_what_its_driver_started(self):
        pid_file = os.path.join(self.dir, "pid")
        self.feature("slow", "import subprocess, time\n"
                     "p = subprocess.Popen(['sleep', '600'])\n"
                     "open(%r, 'w').write(str(p.pid))\n"
                     "time.sleep(600)\n" % pid_file)
        runner = subprocess.Popen(
            [sys.executable, os.path.join(TOOLS_DIR, "verify.py"), "run",
             "slow", "--features", self.features, "--chrome", self.chrome,
             "--log-root", os.path.join(self.dir, "logs")],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        verify_driver.wait_until(lambda: os.path.exists(pid_file) and
                                 os.path.getsize(pid_file), 10, "the pid")
        with open(pid_file, encoding="utf-8") as f:
            started = f.read()
        runner.terminate()
        self.assertNotEqual(0, runner.wait(15))
        verify_driver.wait_until(
            lambda: not os.path.exists("/proc/%s/cmdline" % started), 5,
            "the process the feature started to be gone")

    def command(self, *args):
        if args[0] == "run":
            args += ("--log-root", os.path.join(self.dir, "logs"))
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "verify.py")] +
            list(args), capture_output=True, text=True, check=False)

    def write_map(self, core):
        with open(os.path.join(self.features, "README.md"), "w",
                  encoding="utf-8") as f:
            f.write(README.replace("- `good`\n", core))
        with open(os.path.join(self.features, "good.md"), "w",
                  encoding="utf-8") as f:
            f.write(FEATURE)
        self.feature("good", DRIVE)

    @needs_source
    def test_the_command_lists_a_map(self):
        self.write_map("- `good`\n")
        result = self.command("list", "--features", self.features)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertEqual("good\tcore\n", result.stdout)

    def write_empty_map(self):
        self.empty = os.path.join(self.dir, "empty-features")
        os.makedirs(self.empty)
        with open(os.path.join(self.empty, "README.md"), "w",
                  encoding="utf-8") as f:
            f.write("# Map\n\n## Features\n\nNone.\n\n## Core set\n\n"
                    "None.\n")

    @needs_source
    def test_listing_an_empty_map_says_nothing_to_verify(self):
        self.write_empty_map()
        result = self.command("list", "--features", self.empty)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("nothing to verify yet", result.stdout)

    @needs_source
    def test_running_the_empty_map_is_not_a_pass(self):
        # 3: nothing ran. Not 0, which reads as "verified".
        self.write_empty_map()
        for arguments in (["--all"], ["--core"], []):
            result = self.command("run", *arguments, "--features", self.empty)
            self.assertEqual(3, result.returncode,
                             result.stdout + result.stderr)
            self.assertIn("NOTHING TO VERIFY YET", result.stdout)
            self.assertNotIn("passed", result.stdout)
        self.assertFalse(os.path.exists(os.path.join(self.dir, "logs")))

    @needs_source
    def test_running_an_empty_core_set_is_not_a_pass(self):
        self.write_map("")
        result = self.command("run", "--core", "--features", self.features)
        self.assertEqual(3, result.returncode, result.stdout + result.stderr)
        self.assertIn("NOTHING TO VERIFY YET: the core set", result.stdout)

    @needs_source
    def test_running_nothing_from_a_map_with_features_is_a_usage_error(self):
        self.write_map("")
        result = self.command("run", "--features", self.features)
        self.assertEqual(2, result.returncode)
        self.assertIn("name a feature", result.stderr)


class BrowserCommandTest(unittest.TestCase):
    """PHI_VERIFY_BROWSER_ARGS adds switches to every browser start."""

    def command(self, **env):
        old = {k: os.environ.pop(k, None) for k in ("PHI_VERIFY_BROWSER_ARGS",)}
        os.environ.update(env)
        try:
            session = verify_driver.Session.__new__(verify_driver.Session)
            session._chrome = "chrome"
            session.user_data_dir = "/profile"
            return session._browser_command(["--a"])
        finally:
            os.environ.pop("PHI_VERIFY_BROWSER_ARGS", None)
            os.environ.update({k: v for k, v in old.items() if v is not None})

    def test_without_the_variable_the_command_is_unchanged(self):
        self.assertNotIn("--phi-system-frame", self.command())

    def test_the_variable_adds_its_switches_after_the_fixed_ones(self):
        command = self.command(PHI_VERIFY_BROWSER_ARGS="--phi-system-frame --x=1")
        self.assertEqual(["--a", "--phi-system-frame", "--x=1"], command[-3:])


class DataCoreSwitchTest(unittest.TestCase):
    """The data core's run-time switch: a default run is a data-core run, an
    inherited value is dropped so that it stays one; `run --old-store` sets
    PHI_LINUX_DATA_CORE=0 for the driver (and so the browser and the seed
    tool) until the old store is removed. `--data-core` and a
    feature's own `data_core = True` are kept as no-ops; a feature that
    declares it stays on the data core under `--old-store`."""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def feature(self, name, text):
        with open(os.path.join(self.dir, name + ".py"), "w",
                  encoding="utf-8") as f:
            f.write(text)

    def env(self, feature="plain", option=False, inherited=None,
            old_store=False):
        base = {"PATH": "/bin"}
        if inherited is not None:
            base[verify.DATA_CORE_VARIABLE] = inherited
        return verify.driver_env(base, "run-1", self.dir, feature, option,
                                 old_store)

    def test_without_an_option_the_run_is_on_the_data_core(self):
        self.feature("plain", "def drive(s):\n    pass\n")
        env = self.env()
        self.assertNotIn("PHI_LINUX_DATA_CORE", env)
        self.assertEqual("run-1", env[verify_driver.RUN_VARIABLE])
        self.assertEqual("/bin", env["PATH"])

    def test_the_data_core_option_changes_nothing(self):
        self.feature("plain", "def drive(s):\n    pass\n")
        self.assertEqual(self.env(), self.env(option=True))

    def test_an_inherited_value_is_dropped(self):
        self.feature("plain", "def drive(s):\n    pass\n")
        self.assertNotIn("PHI_LINUX_DATA_CORE", self.env(inherited="0"))
        self.assertNotIn("PHI_LINUX_DATA_CORE", self.env(inherited="1"))

    def test_the_old_store_option_turns_the_data_core_off(self):
        self.feature("plain", "def drive(s):\n    pass\n")
        self.assertEqual("0", self.env(old_store=True)["PHI_LINUX_DATA_CORE"])
        self.assertEqual("0", self.env(old_store=True, inherited="1")
                         ["PHI_LINUX_DATA_CORE"])

    def test_a_feature_that_declares_the_data_core_keeps_it(self):
        self.feature("mounted", "data_core = True\ndef drive(s):\n    pass\n")
        self.assertNotIn("PHI_LINUX_DATA_CORE", self.env("mounted"))
        self.assertNotIn("PHI_LINUX_DATA_CORE",
                         self.env("mounted", old_store=True))
        self.assertTrue(verify.declared_data_core(self.dir, "mounted"))

    def test_a_declaration_with_a_comment_or_trailing_space_counts(self):
        self.feature("noted", "data_core = True  # the mounted store\r\n")
        self.assertTrue(verify.declared_data_core(self.dir, "noted"))

    def test_only_a_true_declaration_counts(self):
        self.feature("off", "data_core = False\n# data_core = True\n")
        self.assertEqual("0", self.env("off", old_store=True)
                         ["PHI_LINUX_DATA_CORE"])
        self.assertFalse(verify.declared_data_core(self.dir, "missing"))

    def test_the_two_options_do_not_go_together(self):
        result = subprocess.run(
            [sys.executable, verify.__file__, "run", "plain", "--data-core",
             "--old-store", "--chrome", os.path.join(self.dir, "chrome")],
            capture_output=True, text=True, timeout=60)
        self.assertEqual(2, result.returncode)
        self.assertIn("not allowed with argument", result.stderr)

    def test_the_run_records_whether_it_was_on_the_data_core(self):
        self.feature("mounted", "data_core = True\n")
        self.feature("plain", "")
        chrome = os.path.join(self.dir, "chrome")
        for names, option, old_store, want in (
                (["plain"], False, False, True),
                (["plain"], True, False, True),
                (["plain"], False, True, False),
                (["mounted"], False, True, True)):
            code, runs = verify.run_features(
                names, features_dir=self.dir, chrome=chrome,
                log_root=os.path.join(self.dir, "logs"), timeout=20,
                out=open(os.devnull, "w", encoding="utf-8"),
                data_core=option, old_store=old_store)
            with open(os.path.join(runs[0].log_dir, "result.json"),
                      encoding="utf-8") as f:
                self.assertIs(want, json.load(f)["data_core"], names)


class NeedsFrameworkSourceTest(unittest.TestCase):
    """Without the framework checkout the lock names (a clone built
    against a framework kit) the tool refuses in one line."""

    def test_every_command_refuses_without_the_checkout(self):
        with tempfile.TemporaryDirectory() as tmp:
            lock = os.path.join(tmp, "framework.lock")
            framework_base.write_lock_pair(
                lock, {"chromium_src": os.path.join(tmp, "none")})
            saved, verify.LOCK = verify.LOCK, lock
            argv, sys.argv = sys.argv, ["verify.py", "list"]
            try:
                with self.assertRaises(SystemExit) as raised:
                    verify.main()
            finally:
                verify.LOCK, sys.argv = saved, argv
        self.assertEqual(
            "verify: tools/verify.py needs a checkout of the framework's "
            "source (docs/BUILD.md, \"What needs the framework's source\")",
            str(raised.exception))


class EmojiFontDirTest(unittest.TestCase):
    """The colour emoji font the tested browser is given (space-emoji E5):
    the framework checkout's test copy, read in place, never copied."""

    def test_is_the_test_font_of_the_checkout_the_lock_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            lock = os.path.join(tmp, "framework.lock")
            framework_base.write_lock_pair(
                lock, {"chromium_src": "/somewhere/src"})
            self.assertEqual(
                "/somewhere/src/third_party/blink/web_tests/third_party/"
                "NotoColorEmoji", verify.emoji_font_dir(lock))


class MovedByTest(unittest.TestCase):
    """Session.move_window's judgement of how far a window moved."""

    lag = verify_driver.MOVE_LAG

    def test_a_window_that_did_not_move_has_not_moved_by_a_small_delta(self):
        # The old rule accepted 0 for any |want| <= MOVE_LAG.
        self.assertFalse(verify_driver.moved_by(0, 30))
        self.assertFalse(verify_driver.moved_by(0, -30))

    def test_a_window_short_of_the_pointer_by_the_lag_has_moved(self):
        self.assertTrue(verify_driver.moved_by(1400, 1400))
        self.assertTrue(verify_driver.moved_by(1400 - self.lag, 1400))
        self.assertFalse(verify_driver.moved_by(1400 - self.lag - 1, 1400))
        self.assertTrue(verify_driver.moved_by(-1400 + self.lag, -1400))

    def test_no_move_is_wanted_when_none_is_asked_for(self):
        self.assertTrue(verify_driver.moved_by(0, 0))
        self.assertFalse(verify_driver.moved_by(5, 0))

    def test_the_wrong_way_or_past_the_pointer_is_not_a_move(self):
        self.assertFalse(verify_driver.moved_by(-100, 200))
        self.assertFalse(verify_driver.moved_by(300, 200))


class RunReportTest(RunTest):
    """What the runner prints and records besides the steps."""

    def run_with(self, names, **extra):
        out = io.StringIO()
        code, runs = verify.run_features(
            list(names), features_dir=self.features, chrome=self.chrome,
            log_root=os.path.join(self.dir, "logs"), timeout=20, out=out,
            **extra)
        return code, runs, out.getvalue()

    def test_each_finished_feature_has_one_progress_line_with_its_place(
            self):
        self.feature("a", "def drive(s:\n")
        self.feature("b", "def drive(s:\n")
        _, _, text = self.run_with(["a", "b"])
        lines = [l for l in text.split("\n") if l.startswith("[")]
        self.assertEqual(2, len(lines), text)
        self.assertRegex(lines[0], r"^\[1/2 \d\d:\d\d:\d\d\] BLOCKED a ")
        self.assertRegex(lines[1], r"^\[2/2 \d\d:\d\d:\d\d\] BLOCKED b ")

    @needs_source
    def test_the_steps_go_to_the_detail_file_and_the_terminal_keeps_progress(
            self):
        self.feature("a", "def drive(s:\n")
        detail = io.StringIO()
        _, runs, text = self.run_with(["a"], detail=detail)
        self.assertIn("SyntaxError", detail.getvalue())
        self.assertNotIn("SyntaxError", text)
        self.assertIn("] BLOCKED a ", text)
        self.assertIn(runs[0].log_dir, text)

    @needs_source
    def test_a_real_crash_in_the_runs_directory_fails_it_and_is_printed(self):
        # The module's own code runs under the guard, with the run's log
        # directory on the command line: it leaves a dump as a crashed
        # process would, then the run is blocked for want of a display.
        self.feature("crashed", (
            "import os, sys, time\n"
            "import minidump_fixture\n"
            "log_dir = sys.argv[sys.argv.index('--log-dir') + 1]\n"
            "os.makedirs(log_dir + '/crash/pending')\n"
            "open(log_dir + '/crash/pending/a.dmp', 'wb').write(\n"
            "    minidump_fixture.build(6, int(time.time()) - 5,\n"
            "                           module={'ptype': 'gpu-process'}))\n"
            "def drive(s):\n    pass\n"))
        detail = io.StringIO()
        code, runs, _ = self.run_with(["crashed"], detail=detail)
        self.assertEqual((1, "fail"), (code, runs[0].result))
        self.assertIn("crash: the gpu-process process crashed with SIGABRT",
                      detail.getvalue())
        self.assertEqual(1, len(self.result(runs[0].log_dir)
                                ["crash"]["failures"]))

    @needs_source
    def test_a_run_without_a_dump_has_an_empty_crash_record(self):
        self.feature("quiet", "def drive(s:\n")
        _, runs, _ = self.run_with(["quiet"])
        self.assertEqual([], self.result(runs[0].log_dir)
                         ["crash"]["failures"])

    def test_the_selection_is_a_key_of_every_result(self):
        self.feature("a", "def drive(s:\n")
        selection = {"mode": "since", "selected": ["a"], "skipped": ["b"]}
        _, runs, _ = self.run_with(["a"], selection=selection)
        self.assertEqual(selection, self.result(runs[0].log_dir)["selection"])

    def test_a_run_by_name_records_the_names_as_its_selection(self):
        self.feature("a", "def drive(s:\n")
        _, runs, _ = self.run_with(["a"])
        self.assertEqual({"mode": "names", "selected": ["a"]},
                         self.result(runs[0].log_dir)["selection"])


class DemoFeaturesTest(unittest.TestCase):
    def test_the_features_that_start_the_demo_library_are_found(self):
        with tempfile.TemporaryDirectory(prefix="verify_test.") as tmp:
            for name, text in (
                    ("README.md", "## Features\n"),
                    ("a.md", "# a\n## Depends on\n"),
                    ("b.md", "# b\n## Depends on\n"),
                    ("c.md", "# c\n## Depends on\n"),
                    ("a.py", "import helper\n"),
                    ("b.py", "import helper2\nh.launch_with_demo(s)\n"
                     if False else "import other\n"),
                    ("c.py", "x = 1\n"),
                    ("helper.py", "def f(s):\n    launch_with_demo(s)\n"),
                    ("other.py", "x = 2\n"),
                    ("helper2.py", "")):
                with open(os.path.join(tmp, name), "w") as f:
                    f.write(text)
            self.assertEqual(["a"], verify.demo_features(
                tmp, ["a", "b", "c"]))


class SinceTest(unittest.TestCase):
    """verify.py run --since: the selection of a client range."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.features = os.path.join(self.dir, "features")
        os.makedirs(self.features)
        for name, text in (
                ("README.md", README.replace("client:tools/verify*.py",
                                             "client:tools/verify.py")
                 .replace("## Core set\n\n- `good`\n", "## Core set\n")
                 + "\n## Smoke set\n\n## Changes nothing in the binary\n\n"
                 "- `client:**/*.md`\n"),
                ("good.md", FEATURE), ("good.py", DRIVE)):
            with open(os.path.join(self.features, name), "w") as f:
                f.write(text)
        self.repo = os.path.join(self.dir, "repo")
        os.makedirs(os.path.join(self.repo, "client"))
        self.git("init", "-q")
        self.git("commit", "-q", "--allow-empty", "-m", "base")

    def git(self, *args):
        subprocess.run(["git", "-C", self.repo, "-c", "user.name=t", "-c",
                        "user.email=t@example.com"] + list(args), check=True,
                       capture_output=True)

    def write(self, name, text):
        with open(os.path.join(self.repo, name), "w") as f:
            f.write(text)

    def select(self, since):
        return verify.select_since(self.features, self.repo, since)

    def test_a_committed_and_an_uncommitted_change_both_count(self):
        self.write("client/a.cc", "x\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "a")
        self.write("client/b.cc", "y\n")
        self.git("add", "-N", "client/b.cc")
        selection = self.select("HEAD~1")
        self.assertEqual("since", selection["mode"])
        self.assertEqual(["good"], selection["selected"])
        self.assertIn("client:client/a.cc", selection["reasons"]["good"])
        self.assertIn("client:client/b.cc", selection["reasons"]["good"])

    def test_a_change_that_alters_nothing_selects_nothing_and_says_so(self):
        self.write("NOTES.md", "x\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "notes")
        selection = self.select("HEAD~1")
        self.assertEqual([], selection["selected"])
        self.assertEqual(["good"], selection["skipped"])
        self.assertEqual(["client:NOTES.md"], selection["ignored"])

    def test_a_new_file_nobody_added_yet_counts(self):
        self.write("client/new.cc", "z\n")
        self.assertIn("client:client/new.cc",
                      self.select("HEAD")["reasons"]["good"])

    def test_a_bad_ref_is_an_error(self):
        with self.assertRaises(SystemExit):
            self.select("nope")


class FrameworkWarningTest(unittest.TestCase):
    def test_a_framework_that_is_not_at_the_locked_commit_is_warned_about(
            self):
        with tempfile.TemporaryDirectory(prefix="verify_test.") as tmp:
            fw, client = os.path.join(tmp, "fw"), os.path.join(tmp, "c")
            os.makedirs(fw)
            os.makedirs(client)
            for cmd in (["init", "-q"], ["commit", "-q", "--allow-empty",
                                         "-m", "x"]):
                subprocess.run(["git", "-C", fw, "-c", "user.name=t", "-c",
                                "user.email=t@e.com"] + cmd, check=True,
                               capture_output=True)
            head = subprocess.run(["git", "-C", fw, "rev-parse", "HEAD"],
                                  capture_output=True, text=True).stdout.strip()
            lock = os.path.join(client, "framework.lock")
            framework_base.write_lock_pair(lock, {"commit": head,
                                                  "chromium_src": fw})
            self.assertEqual([], verify.framework_warnings(client, fw))
            framework_base.write_lock_pair(lock, {"commit": "0" * 40,
                                                  "chromium_src": fw})
            warnings = verify.framework_warnings(client, fw)
            self.assertEqual(1, len(warnings))
            self.assertIn("not at the commit its description names",
                          warnings[0])


class SinceCommandTest(SinceTest):
    def run_verify(self, *args):
        chrome = os.path.join(self.dir, "chrome")
        with open(chrome, "w") as f:
            f.write("#!/bin/sh\n")
        os.chmod(chrome, 0o755)
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "verify.py"), "run",
             "--features", self.features, "--client-repo", self.repo,
             "--chrome", chrome, "--log-root", os.path.join(self.dir, "logs"),
             "--timeout", "20"] + list(args),
            capture_output=True, text=True, check=False)

    @needs_source
    def test_the_command_prints_what_it_selected_and_records_it(self):
        with open(os.path.join(self.features, "good.py"), "w") as f:
            f.write("def drive(s:\n")
        self.write("client/a.cc", "x\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "a")
        result = self.run_verify("--since", "HEAD~1")
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)
        self.assertIn("selected 1 of 1 features since HEAD~1:", result.stdout)
        self.assertIn("good", result.stdout)
        self.assertIn("client:client/a.cc", result.stdout)
        self.assertIn("skipped: none", result.stdout)
        logs = os.path.join(self.dir, "logs")
        found = os.path.join(logs, os.listdir(logs)[0], "result.json")
        with open(found) as f:
            record = json.load(f)["selection"]
        self.assertEqual(["good"], record["selected"])
        self.assertEqual("since", record["mode"])

    @needs_source
    def test_a_change_with_nothing_to_verify_runs_nothing_and_is_no_pass(
            self):
        self.write("NOTES.md", "x\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "notes")
        result = self.run_verify("--since", "HEAD~1")
        self.assertEqual(3, result.returncode, result.stdout)
        self.assertIn("NOTHING TO RUN", result.stdout)
        self.assertFalse(os.path.exists(os.path.join(self.dir, "logs")))

    @needs_source
    def test_since_and_names_do_not_mix(self):
        result = self.run_verify("--since", "HEAD", "good")
        self.assertEqual(2, result.returncode)
        self.assertIn("selects the features itself", result.stderr)


class GuardedDoctorTest(unittest.TestCase):
    """verify.doctor adds the stale-library guard to the driver's doctor."""

    def test_a_stale_library_in_the_locked_build_blocks(self):
        with tempfile.TemporaryDirectory(prefix="verify_test.") as tmp:
            repo, build = os.path.join(tmp, "repo"), os.path.join(
                tmp, "src", "out", "gn")
            os.makedirs(os.path.join(repo, "out", verify.host_arch()))
            os.makedirs(build)
            framework_base.write_lock_pair(
                os.path.join(repo, "framework.lock"),
                {"chromium_src": os.path.join(tmp, "src"),
                 "gn_out": "out/gn"})
            chrome = os.path.join(build, "chrome")
            for path, text in ((chrome, "c"),
                               (os.path.join(build, "libphi_client.so"),
                                "old"),
                               (os.path.join(repo, "out", verify.host_arch(),
                                             "libphi_client.so"), "new")):
                with open(path, "w") as f:
                    f.write(text)
            os.chmod(chrome, 0o755)
            saved = verify.REPO_DIR, verify.LOCK
            verify.REPO_DIR, verify.LOCK = repo, os.path.join(
                repo, "framework.lock")
            try:
                info, problems = verify.doctor(chrome)
            finally:
                verify.REPO_DIR, verify.LOCK = saved
        self.assertEqual("blocked", info["library_guard"])
        self.assertTrue(any("build-client.py --install" in p
                            for p in problems), problems)


if __name__ == "__main__":
    unittest.main()
