#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of the package launcher (the text make_package.py generates). The
script runs beside a FAKE chrome that prints its arguments, one per line,
with HOME and XDG_CONFIG_HOME inside a temporary directory. Run:
python3 tools/phi_launcher_test.py"""

import os
import pty
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import make_package  # noqa: E402

FAKE_CHROME = """#!/bin/sh
for a in "$@"; do printf '%s\\n' "$a"; done
printf 'ARGV0=%s\\n' "$0" >&2
"""


class LauncherTest(unittest.TestCase):
    channel = "canary"

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="phi_launcher_test.")
        self.addCleanup(shutil.rmtree, self.root)
        self.home = os.path.join(self.root, "home")
        self.pkg = os.path.join(self.root, "pkg")
        os.makedirs(self.home)
        os.makedirs(self.pkg)
        with open(os.path.join(self.pkg, "chrome"), "w") as f:
            f.write(FAKE_CHROME)
        os.chmod(os.path.join(self.pkg, "chrome"), 0o755)
        self.launcher = os.path.join(
            self.pkg, make_package.write_launcher(self.pkg, self.channel))

    def env(self, **extra):
        env = {"PATH": os.environ["PATH"], "HOME": self.home,
               "XDG_CONFIG_HOME": os.path.join(self.home, "xdg")}
        env.update(extra)
        return {k: v for k, v in env.items() if v is not None}

    def run_launcher(self, args, launcher=None, **extra):
        out = subprocess.run([launcher or self.launcher] + list(args),
                             env=self.env(**extra), capture_output=True,
                             text=True, timeout=30, cwd=self.root)
        self.assertEqual(0, out.returncode, out.stderr)
        return out.stdout.split("\n")[:-1]

    def default_args(self, base):
        """What the launcher adds when the caller names no directory: the
        canary channel's own directory; nothing for the release channel, whose
        directory is the framework's fallback (chrome_paths_linux.cc)."""
        if self.channel == "release":
            return []
        return ["--user-data-dir=%s/%s" % (
            base, make_package.LAUNCHER_DIRS[self.channel])]

    def test_sh_accepts_the_text(self):
        subprocess.run(["sh", "-n", self.launcher], check=True)

    def test_no_arguments_adds_the_directory_once_under_xdg_config_home(self):
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")),
            self.run_launcher([]))

    def test_other_arguments_follow_unchanged(self):
        got = self.run_launcher(["--skip-onboarding", "a b", "it's \"q\"", ""])
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")) +
            ["--skip-onboarding", "a b", "it's \"q\"", ""], got)

    def test_a_directory_with_equals_is_left_alone(self):
        self.assertEqual(["--user-data-dir=/x", "--a"],
                         self.run_launcher(["--user-data-dir=/x", "--a"]))

    def test_a_single_dash_directory_is_left_alone(self):
        self.assertEqual(["-user-data-dir=/x"],
                         self.run_launcher(["-user-data-dir=/x"]))

    def test_a_directory_given_as_two_arguments_adds_nothing(self):
        # Chromium reads only the "=" form (base/command_line.cc IsSwitch);
        # the caller's form is still the caller's: nothing is added.
        self.assertEqual(["--user-data-dir", "/x"],
                         self.run_launcher(["--user-data-dir", "/x"]))

    def test_a_directory_after_the_terminator_is_not_a_switch(self):
        got = self.run_launcher(["--", "--user-data-dir=/x"])
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")) +
            ["--", "--user-data-dir=/x"], got)

    def test_a_directory_before_the_terminator_counts(self):
        self.assertEqual(["--user-data-dir=/x", "--", "y"],
                         self.run_launcher(["--user-data-dir=/x", "--", "y"]))

    def test_a_similar_switch_is_not_the_directory(self):
        got = self.run_launcher(["--user-data-dir-x=/x"])
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")) +
            ["--user-data-dir-x=/x"], got)

    def test_the_environment_directory_is_left_alone(self):
        self.assertEqual(["--a"], self.run_launcher(
            ["--a"], CHROME_USER_DATA_DIR="/somewhere"))

    def test_chrome_config_home_is_used_first(self):
        base = os.path.join(self.root, "cch")
        self.assertEqual(self.default_args(base),
                         self.run_launcher([], CHROME_CONFIG_HOME=base))

    def test_without_xdg_the_directory_is_under_home_dot_config(self):
        self.assertEqual(
            self.default_args(os.path.join(self.home, ".config")),
            self.run_launcher([], XDG_CONFIG_HOME=None))

    def test_an_empty_xdg_config_home_counts_as_unset(self):
        self.assertEqual(
            self.default_args(os.path.join(self.home, ".config")),
            self.run_launcher([], XDG_CONFIG_HOME=""))

    def test_a_symbolic_link_from_another_directory_finds_chrome(self):
        other = os.path.join(self.root, "bin")
        os.makedirs(other)
        link = os.path.join(other, "phi")
        os.symlink(self.launcher, link)
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")) + ["z"],
            self.run_launcher(["z"], launcher=link))

    def test_the_launcher_replaces_itself_with_chrome(self):
        # exec: chrome's parent is whoever started the launcher.
        with open(os.path.join(self.pkg, "chrome"), "w") as f:
            f.write("#!/bin/sh\necho $PPID\n")
        out = subprocess.Popen([self.launcher, "--user-data-dir=/x"],
                               env=self.env(), stdout=subprocess.PIPE,
                               text=True)
        text = out.communicate(timeout=30)[0]
        self.assertEqual(str(os.getpid()), text.strip())


class ReleaseLauncherTest(LauncherTest):
    channel = "release"


class PackageLauncherKeepsTodaysBehaviourTest(LauncherTest):
    """Beside chrome (the package unpacked and started as ./phi-browser)
    the launcher does what it did before the installed layout: no sandbox
    check, no subcommand, no environment variables."""

    def test_a_restricted_system_does_not_stop_the_package_launcher(self):
        sysroot = os.path.join(self.root, "sys")
        write_sysroot(sysroot, restrict="1", enabled="Y")
        self.assertEqual(["--user-data-dir=/x", "--a"], self.run_launcher(
            ["--user-data-dir=/x", "--a"], PHI_BROWSER_TEST_SYSROOT=sysroot))

    def test_update_as_the_first_argument_goes_to_chrome(self):
        self.assertEqual(["--user-data-dir=/x", "update"],
                         self.run_launcher(["--user-data-dir=/x", "update"]))
        self.assertEqual(
            self.default_args(os.path.join(self.home, "xdg")) + ["update"],
            self.run_launcher(["update"]))

    def test_no_wrapper_variables_are_set(self):
        with open(os.path.join(self.pkg, "chrome"), "w") as f:
            f.write("#!/bin/sh\n"
                    "echo \"CHROME_WRAPPER=${CHROME_WRAPPER-<unset>}\" >&2\n"
                    "echo \"CHROME_DESKTOP=${CHROME_DESKTOP-<unset>}\" >&2\n")
        out = subprocess.run([self.launcher, "--user-data-dir=/x"],
                             env=self.env(), capture_output=True, text=True,
                             timeout=30)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assertIn("CHROME_WRAPPER=<unset>\n", out.stderr)
        self.assertIn("CHROME_DESKTOP=<unset>\n", out.stderr)


class PackageReleaseLauncherKeepsTodaysBehaviourTest(
        PackageLauncherKeepsTodaysBehaviourTest):
    channel = "release"


# The installed layout (install.sh makes it): <root>/versions/<v>/ is the
# package, <root>/current links to it, <root>/phi-browser is a COPY of the
# package's launcher, ~/.local/bin links to that copy.
INSTALLED_CHROME = """#!/bin/sh
for a in "$@"; do printf '%s\\n' "$a"; done
printf 'CHROME_WRAPPER=%s\\n' "${CHROME_WRAPPER-<unset>}" >&2
printf 'CHROME_DESKTOP=%s\\n' "${CHROME_DESKTOP-<unset>}" >&2
printf 'ARGV0=%s\\n' "$0" >&2
: > "$(dirname "$0")/../../started"
"""

# A fake stat(1) for the helper's owner and mode: a test cannot make a
# root-owned setuid file. It answers "<uid> <octal mode>" from the table
# $FAKE_STAT_TABLE (lines "<path>\t<uid> <mode>") for the path it is asked
# about (the last argument) and hands every other path to the real stat.
FAKE_STAT = """#!/bin/sh
for last in "$@"; do :; done
answer=$(awk -F '\\t' -v p="$last" '$1 == p { print $2; exit }' \\
  "$FAKE_STAT_TABLE")
if [ -n "$answer" ]; then
  printf '%s\\n' "$answer"
  exit 0
fi
exec /usr/bin/stat "$@"
"""

# A notification program that records its arguments (one per line, a line
# "CALL" before each call) in $FAKE_NOTIFY_LOG and exits with $FAKE_NOTIFY_RC.
# The tests never talk to a real bus.
FAKE_NOTIFIER = """#!/bin/sh
{ echo CALL; for a in "$@"; do printf '%s\\n' "$a"; done; } >> "$FAKE_NOTIFY_LOG"
exit "${FAKE_NOTIFY_RC:-0}"
"""

INSTALL_SH = """#!/bin/sh
for a in "$@"; do printf 'INSTALL %s\\n' "$a"; done
exit 7
"""

RULE_FILES = {
    "restrict": "proc/sys/kernel/apparmor_restrict_unprivileged_userns",
    "max_ns": "proc/sys/user/max_user_namespaces",
    "clone": "proc/sys/kernel/unprivileged_userns_clone",
    "enabled": "sys/module/apparmor/parameters/enabled",
}
# The AppArmor profile of each channel: one per channel, named after the
# channel's root (Linux-differs: the roots per channel).
PROFILES = {"release": "etc/apparmor.d/phi-browser",
            "canary": "etc/apparmor.d/phi-browser-canary"}


def write_sysroot(sysroot, profile=False, newline=True, **values):
    """Writes the files the sandbox check reads under |sysroot|; a value of
    None leaves the file out (a kernel without that setting). |profile| is
    False, True (the release channel's) or a channel name. |newline| False
    writes each value without a line end: a /proc/sys file read in pieces
    by dash ends that way."""
    os.makedirs(sysroot, exist_ok=True)
    for key, value in values.items():
        if value is None:
            continue
        path = os.path.join(sysroot, RULE_FILES[key])
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(value + ("\n" if newline else ""))
    if profile:
        channel = "release" if profile is True else profile
        path = os.path.join(sysroot, PROFILES[channel])
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write("profile %s {}\n" % os.path.basename(path))


# What Ubuntu 24.04 and later ship: AppArmor on,
# the restriction on, user namespaces otherwise allowed.
UBUNTU = {"restrict": "1", "max_ns": "15000", "clone": None, "enabled": "Y"}
ME = str(os.getuid())


class InstalledLauncherTest(unittest.TestCase):
    channel = "canary"
    # Each channel its own desktop file name, so that two channels installed
    # side by side do not share one (Chromium's own channels differ the same
    # way, chrome/common/channel_info_posix.cc:129-141).
    desktop = "phi-browser-canary.desktop"

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="phi_launcher_test.")
        self.addCleanup(shutil.rmtree, self.tmp)
        self.home = os.path.join(self.tmp, "home")
        self.root = os.path.join(self.home, ".local/share/phi-browser")
        self.version = os.path.join(self.root, "versions", "0.1.0")
        os.makedirs(self.version)
        self.chrome = os.path.join(self.version, "chrome")
        with open(self.chrome, "w") as f:
            f.write(INSTALLED_CHROME)
        os.chmod(self.chrome, 0o755)
        os.symlink(os.path.join("versions", "0.1.0"),
                   os.path.join(self.root, "current"))
        make_package.write_launcher(self.version, self.channel)
        self.launcher = os.path.join(self.root, "phi-browser")
        shutil.copy2(os.path.join(self.version, "phi-browser"), self.launcher)
        self.sysroot = os.path.join(self.tmp, "sys")
        os.makedirs(self.sysroot)
        self.fakebin = os.path.join(self.tmp, "fakebin")
        os.makedirs(self.fakebin)
        with open(os.path.join(self.fakebin, "stat"), "w") as f:
            f.write(FAKE_STAT)
        os.chmod(os.path.join(self.fakebin, "stat"), 0o755)
        self.stat_table = os.path.join(self.tmp, "stat-table")
        open(self.stat_table, "w").close()
        self.started = os.path.join(self.root, "started")

    def fake_stat(self, path, uid, mode):
        with open(self.stat_table, "a") as f:
            f.write("%s\t%s %s\n" % (path, uid, mode))

    def helper(self, uid, mode, path=None, file_mode=0o755):
        """A chrome-sandbox beside chrome (or at |path|) that stat reports
        as owned by |uid| with |mode|."""
        path = path or os.path.join(self.version, "chrome-sandbox")
        with open(path, "w") as f:
            f.write("#!/bin/sh\n")
        os.chmod(path, file_mode)
        # The launcher may ask through the link or the resolved path.
        self.fake_stat(path, uid, mode)
        self.fake_stat(os.path.join(self.root, "current", "chrome-sandbox"),
                       uid, mode)
        return path

    def env(self, **extra):
        env = {"PATH": self.fakebin + ":" + os.environ["PATH"],
               "HOME": self.home,
               "XDG_CONFIG_HOME": os.path.join(self.home, "xdg"),
               "FAKE_STAT_TABLE": self.stat_table,
               "PHI_BROWSER_TEST_SYSROOT": self.sysroot}
        env.update(extra)
        return {k: v for k, v in env.items() if v is not None}

    def launch(self, args, launcher=None, **extra):
        if os.path.exists(self.started):
            os.remove(self.started)
        return subprocess.run([launcher or self.launcher] + list(args),
                              env=self.env(**extra), capture_output=True,
                              text=True, timeout=30, cwd=self.tmp)

    def started_with(self, args, **extra):
        out = self.launch(args, **extra)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assertTrue(os.path.exists(self.started), out.stderr)
        return out.stdout.split("\n")[:-1]

    def assert_refused(self, args=(), **extra):
        out = self.launch(args, **extra)
        self.assertNotEqual(0, out.returncode)
        self.assertFalse(os.path.exists(self.started),
                         "chrome was started: " + out.stderr)
        self.assertIn("sandbox", out.stderr)
        self.assertNotIn("--no-sandbox", out.stdout)
        return out

    def data_args(self):
        if self.channel == "release":
            return []
        return ["--user-data-dir=%s/xdg/%s" % (
            self.home, make_package.LAUNCHER_DIRS[self.channel])]

    # Starting.

    def test_it_starts_the_current_version_with_the_arguments_unchanged(self):
        args = ["a b", "--", "update", "", "it's \"q\"", "--x=1"]
        self.assertEqual(self.data_args() + args, self.started_with(args))

    def test_update_that_is_not_first_goes_to_chrome(self):
        self.assertEqual(self.data_args() + ["--a", "update", "uninstall"],
                         self.started_with(["--a", "update", "uninstall"]))

    def test_a_caller_directory_is_left_alone(self):
        self.assertEqual(["--user-data-dir=/x"],
                         self.started_with(["--user-data-dir=/x"]))

    def test_argv0_is_the_current_link_not_the_resolved_version(self):
        out = self.launch([])
        self.assertIn("ARGV0=%s/current/chrome" % self.root, out.stderr)

    def test_the_wrapper_variables_name_the_stable_launcher(self):
        out = self.launch([])
        self.assertEqual(0, out.returncode, out.stderr)
        self.assertIn("CHROME_WRAPPER=%s\n" % self.launcher, out.stderr)
        self.assertIn("CHROME_DESKTOP=%s\n" % self.desktop, out.stderr)

    def test_a_symbolic_link_in_local_bin_starts_the_same(self):
        bindir = os.path.join(self.home, ".local", "bin")
        os.makedirs(bindir)
        link = os.path.join(bindir, "phi-browser")
        os.symlink(self.launcher, link)
        out = self.launch(["z"], launcher=link)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assertEqual(self.data_args() + ["z"], out.stdout.split("\n")[:-1])
        self.assertIn("CHROME_WRAPPER=%s\n" % self.launcher, out.stderr)

    def test_without_a_current_version_it_says_so(self):
        os.remove(os.path.join(self.root, "current"))
        out = self.launch([])
        self.assertNotEqual(0, out.returncode)
        self.assertIn("current", out.stderr)

    # The sandbox check.

    def test_every_combination_of_the_rule_inputs(self):
        values = [None, "0", "1"]
        for restrict in values:
            for max_ns in [None, "0", "15000"]:
                for clone in values:
                    for enabled in [None, "N", "Y"]:
                        for profile in [False, True]:
                            for helper in [None, "user", "root"]:
                                self.check_combination(
                                    restrict, max_ns, clone, enabled,
                                    profile, helper)

    def check_combination(self, restrict, max_ns, clone, enabled, profile,
                          helper):
        case = dict(restrict=restrict, max_ns=max_ns, clone=clone,
                    enabled=enabled, profile=profile, helper=helper)
        with self.subTest(**case):
            shutil.rmtree(self.sysroot)
            write_sysroot(self.sysroot,
                          profile=self.channel if profile else False,
                          restrict=restrict,
                          max_ns=max_ns, clone=clone, enabled=enabled)
            beside = os.path.join(self.version, "chrome-sandbox")
            if os.path.exists(beside):
                os.remove(beside)
            open(self.stat_table, "w").close()
            if helper == "user":
                self.helper(ME, "755")
            elif helper == "root":
                self.helper("0", "4755")
            # The rule: (1) AppArmor in force, the restriction on, no profile;
            # (2) user namespaces off; either one without a usable helper.
            apparmor_blocks = (enabled == "Y" and restrict == "1" and
                               not profile)
            userns_off = max_ns == "0" or clone == "0"
            refused = helper != "root" and (apparmor_blocks or userns_off)
            out = self.launch(["--x"])
            if refused:
                self.assertNotEqual(0, out.returncode)
                self.assertFalse(os.path.exists(self.started))
            else:
                self.assertEqual(0, out.returncode, out.stderr)
                self.assertEqual(self.data_args() + ["--x"],
                                 out.stdout.split("\n")[:-1])

    def test_ubuntu_without_the_profile_is_refused_with_the_ways_out(self):
        write_sysroot(self.sysroot, **UBUNTU)
        out = self.assert_refused(["--x"])
        self.assertIn("AppArmor", out.stderr)
        self.assertIn("install", out.stderr)
        self.assertIn("apparmor_restrict_unprivileged_userns", out.stderr)
        self.assertIn("PHI_BROWSER_SKIP_SANDBOX_CHECK=1", out.stderr)

    def test_ubuntu_with_the_profile_starts(self):
        write_sysroot(self.sysroot, profile=self.channel, **UBUNTU)
        self.assertEqual(self.data_args(), self.started_with([]))

    # Linux-differs: one root per channel, so one profile per channel:
    # the other channel's profile does not match this chrome.
    def test_the_other_channels_profile_does_not_count(self):
        other = "release" if self.channel == "canary" else "canary"
        write_sysroot(self.sysroot, profile=other, **UBUNTU)
        out = self.assert_refused()
        self.assertIn(PROFILES[self.channel], out.stderr)

    # Linux-differs: the install script's AppArmor step; Choice: the option
    # name: the refusal names the step as
    # install.sh offers it.
    def test_the_refusal_names_the_install_scripts_apparmor_step(self):
        write_sysroot(self.sysroot, **UBUNTU)
        out = self.assert_refused()
        self.assertIn("%s/install.sh --channel %s --apparmor-only" % (
            self.root, self.channel), out.stderr)

    # Linux-differs: the launcher must refuse on Ubuntu 26.04, whose
    # /bin/sh is dash: a value without a line
    # end still counts, in dash and in bash.
    def test_values_without_a_line_end_count_in_dash_and_bash(self):
        shells = [s for s in ("dash", "bash") if shutil.which(s)]
        self.assertIn("bash", shells)
        for shell in shells:
            for values, why in ((UBUNTU, "apparmor_restrict"),
                                ({"max_ns": "0"}, "max_user_namespaces"),
                                ({"clone": "0"}, "unprivileged_userns_clone")):
                with self.subTest(shell=shell, why=why):
                    shutil.rmtree(self.sysroot)
                    write_sysroot(self.sysroot, newline=False, **values)
                    out = subprocess.run(
                        [shell, self.launcher], env=self.env(),
                        capture_output=True, text=True, timeout=30,
                        cwd=self.tmp)
                    self.assertNotEqual(0, out.returncode, out.stderr)
                    self.assertFalse(os.path.exists(self.started))
                    self.assertIn(why, out.stderr)

    # Choice: a start from the desktop icon has
    # no terminal on stderr, so a refusal is also shown as a desktop
    # notification; Mac and Windows have no such refusal.
    def notifier(self, name):
        path = os.path.join(self.fakebin, name)
        with open(path, "w") as f:
            f.write(FAKE_NOTIFIER)
        os.chmod(path, 0o755)

    def notify_calls(self, name):
        """The calls of the fake |name|: a list of argument lists."""
        path = os.path.join(self.tmp, name + ".log")
        if not os.path.exists(path):
            return []
        calls = []
        with open(path) as f:
            lines = f.read().split("\n")[:-1]
        for line in lines:
            if line == "CALL":
                calls.append([])
            else:
                calls[-1].append(line)
        return calls

    def refuse(self, **extra):
        write_sysroot(self.sysroot, **UBUNTU)
        env = {"FAKE_NOTIFY_LOG": os.path.join(self.tmp, "gdbus.log")}
        env.update(extra)
        return self.launch([], **env)

    def only_tools(self):
        """A PATH directory with the tools the launcher needs and no
        notification program."""
        path = os.path.join(self.tmp, "bare")
        os.makedirs(path)
        for tool in ("readlink", "dirname", "head", "id", "cat", "awk",
                     "env", "sed"):
            os.symlink(shutil.which(tool), os.path.join(path, tool))
        os.symlink(os.path.join(self.fakebin, "stat"),
                   os.path.join(path, "stat"))
        return path

    def test_a_refusal_without_a_terminal_sends_one_gdbus_notification(self):
        self.notifier("gdbus")
        out = self.refuse(FAKE_NOTIFY_LOG=os.path.join(self.tmp, "gdbus.log"))
        self.assertEqual(1, out.returncode)
        self.assertIn("apparmor_restrict_unprivileged_userns", out.stderr)
        calls = self.notify_calls("gdbus")
        self.assertEqual(1, len(calls), calls)
        args = calls[0]
        self.assertEqual(["call", "--session", "--dest",
                          "org.freedesktop.Notifications", "--object-path",
                          "/org/freedesktop/Notifications", "--method",
                          "org.freedesktop.Notifications.Notify", "--"], args[:9])
        # Notify(app_name, replaces_id, app_icon, summary, body, actions,
        # hints, expire_timeout): read with notify-send on a private bus.
        # "--": gdbus would take the "-1" for an option.
        name, replaces, icon, summary, body, actions, hints, expire = args[9:]
        # gdbus reads each argument as GVariant text: strings in quotes.
        self.assertEqual("'%s'" % make_package.desktop_entry.MENU_NAMES[
            self.channel], name)
        self.assertEqual("0", replaces)
        self.assertEqual("'%s'" % make_package.desktop_entry.base_name(
            self.channel), icon)
        self.assertEqual("'Phi did not start'", summary)
        self.assertIn("%s/install.sh --channel %s --apparmor-only" % (
            self.root, self.channel), body)
        self.assertTrue(body.startswith("'") and body.endswith("'"), body)
        self.assertNotIn("\n", body)
        self.assertEqual(("[]", "{}", "-1"), (actions, hints, expire))

    def test_the_notification_does_not_change_the_text_or_the_exit_code(self):
        write_sysroot(self.sysroot, **UBUNTU)
        plain = self.launch([])
        self.notifier("gdbus")
        shown = self.refuse()
        self.assertEqual(1, len(self.notify_calls("gdbus")))
        self.assertEqual((plain.returncode, plain.stderr, plain.stdout),
                         (shown.returncode, shown.stderr, shown.stdout))

    def test_without_gdbus_notify_send_gets_the_same_words(self):
        self.notifier("notify-send")
        self.refuse(FAKE_NOTIFY_LOG=os.path.join(self.tmp, "notify-send.log"),
                    PATH=self.only_tools() + ":" + self.fakebin)
        calls = self.notify_calls("notify-send")
        self.assertEqual(1, len(calls), calls)
        args = calls[0]
        self.assertEqual(
            ["--app-name=" + make_package.desktop_entry.MENU_NAMES[
                self.channel],
             "--icon=" + make_package.desktop_entry.base_name(self.channel),
             "Phi did not start"], args[:3])
        self.assertIn("--apparmor-only", args[3])
        self.assertEqual(4, len(args))

    def test_with_neither_program_only_stderr_speaks(self):
        out = self.refuse(PATH=self.only_tools())
        self.assertEqual(1, out.returncode)
        self.assertIn("apparmor_restrict_unprivileged_userns", out.stderr)

    def test_a_failing_gdbus_changes_nothing_and_is_not_followed(self):
        write_sysroot(self.sysroot, **UBUNTU)
        plain = self.launch([])
        self.notifier("gdbus")
        self.notifier("notify-send")
        out = self.refuse(FAKE_NOTIFY_RC="3", FAKE_NOTIFY_LOG=os.path.join(
            self.tmp, "gdbus.log"))
        self.assertEqual((plain.returncode, plain.stderr),
                         (out.returncode, out.stderr))
        self.assertEqual(1, len(self.notify_calls("gdbus")))
        self.assertEqual([], self.notify_calls("notify-send"))

    def test_a_terminal_on_stderr_gets_no_notification(self):
        self.notifier("gdbus")
        write_sysroot(self.sysroot, **UBUNTU)
        master, slave = pty.openpty()
        try:
            proc = subprocess.run(
                [self.launcher], env=self.env(FAKE_NOTIFY_LOG=os.path.join(
                    self.tmp, "gdbus.log")),
                stdout=subprocess.DEVNULL, stderr=slave, timeout=30,
                cwd=self.tmp)
        finally:
            os.close(slave)
            os.close(master)
        self.assertEqual(1, proc.returncode)
        self.assertEqual([], self.notify_calls("gdbus"))

    def test_a_start_that_is_not_refused_sends_nothing(self):
        self.notifier("gdbus")
        self.notifier("notify-send")
        write_sysroot(self.sysroot, profile=self.channel, **UBUNTU)
        self.started_with([], FAKE_NOTIFY_LOG=os.path.join(
            self.tmp, "gdbus.log"))
        self.assertEqual([], self.notify_calls("gdbus"))
        self.assertEqual([], self.notify_calls("notify-send"))

    def test_user_namespaces_off_is_notified_with_its_reason(self):
        self.notifier("gdbus")
        write_sysroot(self.sysroot, max_ns="0")
        out = self.launch([], FAKE_NOTIFY_LOG=os.path.join(
            self.tmp, "gdbus.log"))
        self.assertEqual(1, out.returncode)
        calls = self.notify_calls("gdbus")
        self.assertEqual(1, len(calls), calls)
        self.assertIn("user namespaces", calls[0][13])

    def test_quotes_and_backslashes_in_the_path_stay_one_string(self):
        # The strings are GVariant text: a quote or backslash in the
        # install path must not end the string early.
        self.notifier("gdbus")
        write_sysroot(self.sysroot, **UBUNTU)
        odd = os.path.join(self.tmp, "o'd\\d")
        os.makedirs(odd)
        launcher = os.path.join(odd, "phi-browser")
        shutil.copy2(self.launcher, launcher)
        os.symlink(self.root + "/current", odd + "/current")
        self.launch([], launcher=launcher, FAKE_NOTIFY_LOG=os.path.join(
            self.tmp, "gdbus.log"))
        body = self.notify_calls("gdbus")[0][13]
        self.assertIn("o\\'d\\\\d/install.sh", body)

    def test_user_namespaces_off_is_refused_with_its_reason(self):
        write_sysroot(self.sysroot, max_ns="0")
        out = self.assert_refused()
        self.assertIn("max_user_namespaces", out.stderr)

    def test_a_helper_chromium_would_reject_does_not_count(self):
        write_sysroot(self.sysroot, **UBUNTU)
        # setuid_sandbox_host.cc: root, setuid, executable by others, and
        # executable by us.
        for uid, mode, file_mode in [("0", "4750", 0o755),
                                     ("0", "755", 0o755),
                                     (ME, "4755", 0o755),
                                     ("0", "4755", 0o644)]:
            with self.subTest(uid=uid, mode=mode, file_mode=oct(file_mode)):
                open(self.stat_table, "w").close()
                self.helper(uid, mode, file_mode=file_mode)
                self.assert_refused()

    def test_a_usable_helper_beside_chrome_starts(self):
        write_sysroot(self.sysroot, **UBUNTU)
        self.helper("0", "4755")
        self.assertEqual(self.data_args(), self.started_with([]))

    def devel_helper(self, uid="0", mode="4755"):
        path = os.path.join(self.tmp, "devel-sandbox")
        with open(path, "w") as f:
            f.write("#!/bin/sh\n")
        os.chmod(path, 0o755)
        self.fake_stat(path, uid, mode)
        return path

    def test_chrome_devel_sandbox_counts_when_chromium_would_use_it(self):
        write_sysroot(self.sysroot, **UBUNTU)
        path = self.devel_helper()
        self.assertEqual(self.data_args(),
                         self.started_with([], CHROME_DEVEL_SANDBOX=path))

    def test_chrome_devel_sandbox_that_is_not_usable_is_refused(self):
        write_sysroot(self.sysroot, **UBUNTU)
        path = self.devel_helper(uid=ME)
        self.assert_refused(CHROME_DEVEL_SANDBOX=path)
        self.assert_refused(CHROME_DEVEL_SANDBOX="")
        self.assert_refused(
            CHROME_DEVEL_SANDBOX=os.path.join(self.tmp, "missing"))

    def test_chrome_devel_sandbox_is_ignored_beside_a_chrome_sandbox(self):
        # Chromium takes chrome-sandbox beside chrome whenever it exists.
        write_sysroot(self.sysroot, **UBUNTU)
        self.helper(ME, "755")
        self.assert_refused(CHROME_DEVEL_SANDBOX=self.devel_helper())

    def test_chrome_devel_sandbox_is_ignored_for_a_chrome_not_ours(self):
        # Chromium reads the variable only when chrome belongs to the user.
        write_sysroot(self.sysroot, **UBUNTU)
        path = self.devel_helper()
        self.fake_stat(os.path.join(self.root, "current", "chrome"), "0",
                       "755")
        self.fake_stat(self.chrome, "0", "755")
        self.assert_refused(CHROME_DEVEL_SANDBOX=path)

    def test_the_skip_variable_starts_chrome_unchanged(self):
        write_sysroot(self.sysroot, **UBUNTU)
        self.assertEqual(
            self.data_args() + ["--x"],
            self.started_with(["--x"], PHI_BROWSER_SKIP_SANDBOX_CHECK="1"))

    def test_another_skip_value_does_not_skip(self):
        write_sysroot(self.sysroot, **UBUNTU)
        for value in ["0", "yes", ""]:
            with self.subTest(value=value):
                self.assert_refused(PHI_BROWSER_SKIP_SANDBOX_CHECK=value)

    def test_the_callers_no_sandbox_skips_the_check_and_changes_nothing(self):
        write_sysroot(self.sysroot, **UBUNTU)
        for flag in ["--no-sandbox", "-no-sandbox", "--no-sandbox=1"]:
            with self.subTest(flag=flag):
                self.assertEqual(self.data_args() + ["a", flag],
                                 self.started_with(["a", flag]))

    def test_no_sandbox_after_the_terminator_is_not_a_switch(self):
        write_sysroot(self.sysroot, **UBUNTU)
        self.assert_refused(["--", "--no-sandbox"])

    def test_a_similar_switch_is_not_no_sandbox(self):
        write_sysroot(self.sysroot, **UBUNTU)
        self.assert_refused(["--no-sandboxes"])

    # update and uninstall.

    def install_sh(self, mode=0o755):
        path = os.path.join(self.root, "install.sh")
        with open(path, "w") as f:
            f.write(INSTALL_SH)
        os.chmod(path, mode)

    def test_update_runs_the_installed_script_with_the_channel(self):
        self.install_sh()
        out = self.launch(["update", "--version", "0.2.0", "a b"])
        self.assertEqual(7, out.returncode, out.stderr)
        self.assertEqual(["INSTALL --channel", "INSTALL " + self.channel,
                          "INSTALL --version", "INSTALL 0.2.0",
                          "INSTALL a b"], out.stdout.split("\n")[:-1])
        self.assertFalse(os.path.exists(self.started))

    def test_uninstall_runs_the_installed_script_with_uninstall(self):
        self.install_sh()
        out = self.launch(["uninstall", "--purge"])
        self.assertEqual(7, out.returncode, out.stderr)
        self.assertEqual(["INSTALL --channel", "INSTALL " + self.channel,
                          "INSTALL --uninstall", "INSTALL --purge"],
                         out.stdout.split("\n")[:-1])
        self.assertFalse(os.path.exists(self.started))

    def test_update_and_uninstall_need_no_usable_sandbox(self):
        write_sysroot(self.sysroot, **UBUNTU)
        self.install_sh()
        for word in ["update", "uninstall"]:
            with self.subTest(word=word):
                self.assertEqual(7, self.launch([word]).returncode)

    def test_without_the_installed_script_they_say_so(self):
        for mode in [None, 0o644]:
            if mode is not None:
                self.install_sh(mode)
            for word in ["update", "uninstall"]:
                with self.subTest(word=word, mode=mode):
                    out = self.launch([word])
                    self.assertNotEqual(0, out.returncode)
                    self.assertIn("install.sh", out.stderr)
                    self.assertFalse(os.path.exists(self.started))

    def test_through_the_local_bin_link_update_finds_the_script(self):
        self.install_sh()
        bindir = os.path.join(self.home, ".local", "bin")
        os.makedirs(bindir)
        link = os.path.join(bindir, "phi-browser")
        os.symlink(self.launcher, link)
        self.assertEqual(7, self.launch(["update"], launcher=link).returncode)


class InstalledReleaseLauncherTest(InstalledLauncherTest):
    channel = "release"
    desktop = "phi-browser.desktop"


if __name__ == "__main__":
    unittest.main()
