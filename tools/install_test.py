#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of tools/install.sh, run as a real script (bash) against a server on
127.0.0.1 that serves fake release tarballs built here, with HOME in a
throw-away directory. Fake uname / getconf / ldd / id / tar go first on PATH
where a check needs them. Every proxy variable points at a closed local port,
so nothing reaches a host outside the machine. Run:
python3 tools/install_test.py"""

import hashlib
import http.server
import io
import os
import pty
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

# Where each expectation comes from. Mac has no installer and Windows' is an
# .exe; the sources are deliberate Linux differences (Linux-differs: what
# differs), Windows' installer where it translates (Windows: phibrowser-win
# installer/phi-installer.nsi:<line>), and small choices made for Linux
# (Choice: what was chosen). Each class names its source; a test with
# another names its own.

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(TOOLS_DIR, "install.sh")
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import desktop_entry  # noqa: E402
import desktop_entry_test  # noqa: E402
import make_package  # noqa: E402

# A real ELF that keeps running: a version "in use" is one whose chrome runs.
SLEEP = shutil.which("sleep")
WAIT_LIMIT = 30  # seconds; every wait of these tests ends by then


class Server:
    """Serves |files| (path -> bytes) on 127.0.0.1. |behaviour| maps a path to
    "half" (sends half the bytes, then closes) or "hang" (sends half the bytes,
    then waits for |release|). Every request path is logged."""

    def __init__(self):
        self.files = {}
        self.behaviour = {}
        self.requests = []
        self.release = threading.Event()
        self.hanging = threading.Event()
        server = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                server.requests.append(self.path)
                body = server.files.get(self.path)
                if body is None:
                    self.send_error(404)
                    return
                how = server.behaviour.get(self.path)
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if how is None:
                    self.wfile.write(body)
                    return
                self.wfile.write(body[:len(body) // 2])
                self.wfile.flush()
                if how == "hang":
                    server.hanging.set()
                    server.release.wait(WAIT_LIMIT)

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.httpd.daemon_threads = True
        self.base = "http://127.0.0.1:%d/phibrowser/phibrowser-linux" % (
            self.httpd.server_address[1])
        self.prefix = "/phibrowser/phibrowser-linux"
        self.thread = threading.Thread(target=self.httpd.serve_forever)
        self.thread.start()

    def stop(self):
        self.release.set()
        self.httpd.shutdown()
        self.httpd.server_close()
        self.thread.join(WAIT_LIMIT)


def fake_icon_root(tag):
    """A directory with the repository's icon files, each holding |tag| and
    its own path; returns it (the caller removes it)."""
    src = tempfile.mkdtemp(prefix="install_test_src.")
    for source, _ in desktop_entry.icons("release"):
        path = os.path.join(src, source)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write("%s %s\n" % (tag, source))
    return src


def tarball(version, arch="x86_64", channel="release", top=None, extra=None,
            drop=(), version_text=None, chrome=None, desktop=True,
            icon_tag="icon-1", install_sh=None):
    """A release tarball as tools/make_package.py --tarball writes it:
    one top-level directory <version>/ with chrome, libphi_client.so, the
    launcher phi-browser, VERSION, CHANNEL, SHA256SUMS and desktop/,
    the entry and the icons, each icon holding |icon_tag|, and
    install.sh holding |install_sh| when it is given (0.1.1's packages
    have none). Arguments bend it."""
    top = top or version
    pkg = tempfile.mkdtemp(prefix="install_test_pkg.")
    try:
        make_package.write_launcher(pkg, channel)
        if desktop:
            src = fake_icon_root(icon_tag)
            saved = make_package.ICON_ROOT
            make_package.ICON_ROOT = src
            try:
                make_package.add_desktop(pkg, channel)
            finally:
                make_package.ICON_ROOT = saved
                shutil.rmtree(src)
        with open(os.path.join(pkg, "VERSION"), "w") as f:
            f.write((version_text or version) + "\n")
        with open(os.path.join(pkg, "CHANNEL"), "w") as f:
            f.write(channel + "\n")
        shutil.copy(chrome or SLEEP, os.path.join(pkg, "chrome"))
        with open(os.path.join(pkg, "libphi_client.so"), "w") as f:
            f.write("not a library\n")
        with open(os.path.join(pkg, "SHA256SUMS"), "w") as f:
            f.write("")
        if install_sh is not None:
            with open(os.path.join(pkg, "install.sh"), "w") as f:
                f.write(install_sh)
            os.chmod(os.path.join(pkg, "install.sh"), 0o755)
        for name in drop:
            os.remove(os.path.join(pkg, name))
        data = io.BytesIO()
        with tarfile.open(fileobj=data, mode="w:gz") as tar:
            tar.add(pkg, arcname=top)
            for name, body in (extra or {}).items():
                info = tarfile.TarInfo(name)
                if isinstance(body, tuple):  # ("symlink", target)
                    info.type = tarfile.SYMTYPE
                    info.linkname = body[1]
                    tar.addfile(info)
                    continue
                info.size = len(body)
                tar.addfile(info, io.BytesIO(body))
        return data.getvalue()
    finally:
        shutil.rmtree(pkg)


def tarball_name(version, arch="x86_64"):
    return "phi-browser-%s-%s.tar.gz" % (version, arch)


FAKE_UNAME = """#!/bin/sh
[ "$1" = -m ] && { echo "${FAKE_UNAME_M}"; exit 0; }
exec /usr/bin/uname "$@"
"""
FAKE_GETCONF = """#!/bin/sh
if [ "$1" = GNU_LIBC_VERSION ]; then
  [ -n "$FAKE_GLIBC" ] || { echo "getconf: Unrecognized variable" >&2; exit 1; }
  echo "$FAKE_GLIBC"; exit 0
fi
exec /usr/bin/getconf "$@"
"""
FAKE_ID = """#!/bin/sh
[ "$1" = -u ] && { echo "${FAKE_UID}"; exit 0; }
exec /usr/bin/id "$@"
"""
REFRESH_TOOLS = ("update-desktop-database", "gtk-update-icon-cache")
FAKE_REFRESH = """#!/bin/sh
echo "{0} $*" >>"$FAKE_REFRESH_LOG"
[ -z "$FAKE_REFRESH_FAIL" ] || {{ echo "ALARM from {0}"; echo "ALARM from {0}" >&2; exit 1; }}
"""
FAKE_LDD = """#!/bin/sh
for f in "$@"; do
  echo "$f:"
  case $f in
    */chrome) printf '%b' "${FAKE_LDD_CHROME-}" ;;
    */libphi_client.so) printf '%b' "${FAKE_LDD_CLIENT-}" ;;
  esac
done
"""


class InstallTestBase(unittest.TestCase):
    channel = "release"

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="install_test.")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.home = os.path.join(self.tmp, "home")
        os.makedirs(self.home)
        self.fakebin = os.path.join(self.tmp, "fakebin")
        os.makedirs(self.fakebin)
        self.sysroot = os.path.join(self.tmp, "sysroot")
        os.makedirs(self.sysroot)
        self.server = Server()
        self.addCleanup(self.server.stop)
        self.procs = []
        self.addCleanup(self.stop_procs)
        self.root = os.path.join(self.home, ".local/share/phi-browser")
        self.link = os.path.join(self.home, ".local/bin/phi-browser")
        self.apps = os.path.join(self.home, ".local/share/applications")
        self.icons = os.path.join(self.home, ".local/share/icons/hicolor")
        self.entry = os.path.join(self.apps, "phi-browser.desktop")
        # The cache refresh tools log their arguments; the machine's own are
        # never run.
        self.refresh_log = os.path.join(self.tmp, "refresh.log")
        for tool in REFRESH_TOOLS:
            self.fake(tool, FAKE_REFRESH.format(tool))

    def stop_procs(self):
        for p in self.procs:
            if p.poll() is None:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                p.wait(WAIT_LIMIT)

    def fake(self, name, text):
        path = os.path.join(self.fakebin, name)
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, 0o755)

    def publish(self, version, latest=True, arch="x86_64", body=None,
                sha=None, **kw):
        body = body if body is not None else tarball(version, arch=arch, **kw)
        name = tarball_name(version, arch)
        where = "%s/releases/download/v%s/" % (self.server.prefix, version)
        self.server.files[where + name] = body
        if sha is None:
            sha = "%s  %s\n" % (hashlib.sha256(body).hexdigest(), name)
        if sha is not False:
            self.server.files[where + name + ".sha256"] = sha.encode()
        if latest:
            self.server.files[self.server.prefix +
                              "/releases/latest/download/VERSION"] = (
                                  version + "\n").encode()
        return where + name

    def env(self, **extra):
        trap = "http://127.0.0.1:9"
        env = {"PATH": self.fakebin + ":" + os.environ["PATH"],
               "HOME": self.home,
               "XDG_CONFIG_HOME": os.path.join(self.home, ".config"),
               "XDG_CACHE_HOME": os.path.join(self.home, ".cache"),
               "PHI_BROWSER_INSTALL_BASE": self.server.base,
               "FAKE_REFRESH_LOG": self.refresh_log,
               # An empty system: no restriction, no terminal; a test of
               # the AppArmor step gives its own. The machine's own /proc,
               # /etc and /dev/tty are never read.
               "PHI_BROWSER_TEST_SYSROOT": self.sysroot,
               "LC_ALL": "C"}
        for name in ("http_proxy", "https_proxy", "all_proxy"):
            env[name] = env[name.upper()] = trap
        env["no_proxy"] = env["NO_PROXY"] = "127.0.0.1,localhost,::1"
        env.update(extra)
        return {k: v for k, v in env.items() if v is not None}

    def run_script(self, args=(), script=SCRIPT, stdin=None, **extra):
        cmd = ["bash", script] + list(args) if stdin is None else (
            ["bash", "-s", "--"] + list(args))
        return subprocess.run(cmd, env=self.env(**extra), input=stdin,
                              capture_output=True, timeout=120, cwd=self.tmp,
                              text=stdin is None or isinstance(stdin, str))

    def start_script(self, args=(), **extra):
        p = subprocess.Popen(["bash", SCRIPT] + list(args),
                             env=self.env(**extra), stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, text=True, cwd=self.tmp,
                             start_new_session=True)
        self.procs.append(p)
        return p

    def ok(self, args=(), **extra):
        out = self.run_script(args, **extra)
        self.assertEqual(0, out.returncode, out.stdout + out.stderr)
        return out

    def fails(self, args=(), **extra):
        out = self.run_script(args, **extra)
        self.assertNotEqual(0, out.returncode, out.stdout + out.stderr)
        return out

    def tree(self, top=None):
        """Every path under |top| (HOME by default) with its kind: a link's
        target, "dir", or a file's mode and size. The lock file is left out
        (it stays by design and holds the pid of the last run)."""
        top = top or self.home
        result = {}
        for dirpath, dirnames, filenames in os.walk(top):
            for name in dirnames + filenames:
                path = os.path.join(dirpath, name)
                rel = os.path.relpath(path, top)
                if name == ".lock":
                    continue
                if os.path.islink(path):
                    result[rel] = "-> " + os.readlink(path)
                elif os.path.isdir(path):
                    result[rel] = "dir"
                else:
                    st = os.stat(path)
                    result[rel] = "%o %d" % (st.st_mode & 0o7777, st.st_size)
        return result

    def tools_path(self, leave_out):
        """A PATH of links to the real tools, without |leave_out|."""
        bindir = os.path.join(self.tmp, "tools-" + "-".join(leave_out))
        os.makedirs(bindir)
        for name in ("bash", "curl", "wget", "sha256sum", "tar", "gzip",
                     "flock", "uname", "getconf", "id", "ldd", "mktemp",
                     "mv", "ln", "rm", "mkdir", "cp", "chmod", "readlink",
                     "cat", "ls", "dirname", "sleep", "touch"):
            real = shutil.which(name)
            if real and name not in leave_out:
                os.symlink(real, os.path.join(bindir, name))
        return bindir

    def current(self):
        return os.readlink(os.path.join(self.root, "current"))

    def state(self):
        with open(os.path.join(self.root, "install-state")) as f:
            return dict(line.rstrip("\n").split("=", 1) for line in f)

    def versions(self):
        return sorted(os.listdir(os.path.join(self.root, "versions")))

    def assert_installed(self, version, channel="release", arch="x86_64"):
        root = self.root
        self.assertEqual("versions/" + version, self.current())
        for name in ("chrome", "VERSION", "phi-browser", "libphi_client.so"):
            self.assertTrue(os.path.exists(
                os.path.join(root, "versions", version, name)), name)
        launcher = os.path.join(root, "phi-browser")
        self.assertFalse(os.path.islink(launcher))
        with open(launcher) as a, open(os.path.join(
                root, "versions", version, "phi-browser")) as b:
            self.assertEqual(b.read(), a.read())
        self.assertEqual(0o755, os.stat(launcher).st_mode & 0o777)
        self.assertEqual(0o755, os.stat(
            os.path.join(root, "install.sh")).st_mode & 0o777)
        self.assertEqual({"version": version, "channel": channel,
                          "arch": arch},
                         {k: v for k, v in self.state().items()
                          if k != "previous"})
        self.assertEqual(os.path.join(root, "phi-browser"),
                         os.readlink(self.link))
        self.assertEqual([], [n for n in os.listdir(root)
                              if n.startswith(".") and n != ".lock"])

    def install(self, version, args=(), **extra):
        self.publish(version)
        return self.ok(args, **extra)

    def with_bin(self):
        """A PATH with ~/.local/bin in it: the start hint is one line."""
        return os.path.join(self.home, ".local/bin") + ":" + self.env()["PATH"]

    def assert_ends(self, text, *lines):
        """|text| ends with |lines|, the line before them blank."""
        got = text.rstrip("\n").split("\n")
        self.assertEqual([""] + list(lines), got[-len(lines) - 1:], text)

    def run_chrome(self, version):
        """Starts versions/<version>/chrome (a copy of sleep): that version
        is then in use."""
        chrome = os.path.join(self.root, "versions", version, "chrome")
        p = subprocess.Popen([chrome, str(WAIT_LIMIT * 4)],
                             start_new_session=True)
        self.procs.append(p)
        deadline = time.time() + WAIT_LIMIT
        while time.time() < deadline:
            try:
                if os.readlink("/proc/%d/exe" % p.pid) == os.path.realpath(
                        chrome):
                    return p
            except OSError:
                pass
            time.sleep(0.05)
        self.fail("chrome did not start within %d s" % WAIT_LIMIT)

class OptionsTest(InstallTestBase):
    # Choice: the options; no --yes, no --with-apparmor; --no-desktop.
    def test_bash_accepts_the_text(self):
        subprocess.run(["bash", "-n", SCRIPT], check=True)

    def test_help_prints_the_options_and_changes_nothing(self):
        out = self.ok(["--help"])
        for word in ("--channel", "--version", "--uninstall", "--purge",
                     "--dry-run", "--no-desktop"):
            self.assertIn(word, out.stdout)
        self.assertEqual({}, self.tree())
        self.assertEqual([], self.server.requests)

    def test_unknown_options_are_errors_and_change_nothing(self):
        self.publish("0.1.0")
        for args in (["--with-apparmor"], ["--yes"],
                     ["--bogus"], ["extra"], ["--channel"],
                     ["--channel", "beta"], ["--version"],
                     ["--version", "1.2"], ["--version", "../0.1.0"],
                     ["--purge"]):
            with self.subTest(args=args):
                out = self.fails(args)
                self.assertIn("install.sh:", out.stderr)
                self.assertEqual({}, self.tree())
        self.assertEqual([], self.server.requests)

    # Linux-differs: canary: "not published yet", nothing installed.
    def test_canary_is_not_published_yet(self):
        self.publish("0.1.0")
        out = self.fails(["--channel", "canary"])
        self.assertIn("not published yet", out.stderr)
        self.assertEqual({}, self.tree())
        self.assertEqual([], self.server.requests)


class ChecksTest(InstallTestBase):
    # Choice: root, machine, tools; glibc: see its tests.
    def setUp(self):
        super().setUp()
        self.publish("0.1.0")

    def refused(self, needle, args=(), **extra):
        out = self.fails(args, **extra)
        self.assertIn(needle, out.stderr)
        self.assertEqual({}, self.tree())
        self.assertEqual([], self.server.requests)
        return out

    def test_root_is_refused_with_the_reason(self):
        self.fake("id", FAKE_ID)
        self.refused("not as root", FAKE_UID="0")

    def test_other_machines_are_refused(self):
        self.fake("uname", FAKE_UNAME)
        for machine in ("i686", "armv7l", "riscv64", ""):
            with self.subTest(machine=machine):
                self.refused("x86_64 and aarch64", FAKE_UNAME_M=machine)

    def test_arm64_counts_as_aarch64(self):
        self.fake("uname", FAKE_UNAME)
        self.publish("0.1.0", arch="aarch64")
        self.ok(FAKE_UNAME_M="arm64")
        self.assert_installed("0.1.0", arch="aarch64")
        self.assertTrue(any(r.endswith(tarball_name("0.1.0", "aarch64"))
                            for r in self.server.requests))

    # Linux-differs: glibc 2.38 or newer.
    def test_old_glibc_is_refused_naming_the_needed_version(self):
        self.fake("getconf", FAKE_GETCONF)
        for value in ("glibc 2.37", "glibc 2.35", "glibc 1.99"):
            with self.subTest(value=value):
                out = self.refused("glibc 2.38 or newer", FAKE_GLIBC=value)
                self.assertIn("Ubuntu 24.04, Debian 13, Fedora 39",
                              out.stderr)

    # Linux-differs: glibc 2.38 or newer.
    def test_new_enough_glibc_passes(self):
        self.fake("getconf", FAKE_GETCONF)
        for value in ("glibc 2.38", "glibc 2.43", "glibc 3.0"):
            with self.subTest(value=value):
                self.ok(["--dry-run"], FAKE_GLIBC=value)

    # Linux-differs: glibc 2.38 or newer (no GNU_LIBC_VERSION: not glibc).
    def test_a_system_without_glibc_is_refused(self):
        self.fake("getconf", FAKE_GETCONF)
        self.refused("needs glibc", FAKE_GLIBC="")

    def test_each_needed_tool_is_checked_first(self):
        for leave_out, needle in ((["curl", "wget"], "curl or wget"),
                                  (["sha256sum"], "sha256sum"),
                                  (["tar"], "tar"), (["flock"], "flock"),
                                  (["gzip"], "gzip")):
            with self.subTest(leave_out=leave_out):
                out = self.fails(PATH=self.tools_path(leave_out))
                self.assertIn("needs " + needle, out.stderr)
                self.assertEqual({}, self.tree())
        self.assertEqual([], self.server.requests)

    def test_wget_alone_is_enough(self):
        if not shutil.which("wget"):
            self.skipTest("no wget on this machine")
        self.ok(PATH=self.tools_path(["curl"]))
        self.assert_installed("0.1.0")


class InstallTest(InstallTestBase):
    # Linux-differs: curl | bash, the root per channel, GitHub release
    # attachments; Choice: the VERSION attachment, the addresses.
    def test_a_fresh_install_lays_out_the_tree(self):
        self.publish("0.1.0")
        out = self.ok()
        self.assert_installed("0.1.0")
        self.assertEqual(["0.1.0"], self.versions())
        self.assertIn("0.1.0", out.stdout)
        self.assertEqual(
            [self.server.prefix + "/releases/latest/download/VERSION",
             self.server.prefix + "/releases/download/v0.1.0/" +
             tarball_name("0.1.0"),
             self.server.prefix + "/releases/download/v0.1.0/" +
             tarball_name("0.1.0") + ".sha256"],
            sorted(self.server.requests, key=len))
        tree = self.tree()
        self.assertEqual("dir", tree[".local/share/phi-browser/versions"])
        self.assertEqual("755 %d" % os.path.getsize(SLEEP),
                         tree[".local/share/phi-browser/versions/0.1.0/chrome"])

    def test_version_picks_that_version_without_the_latest_line(self):
        self.publish("0.1.0", latest=False)
        self.publish("0.2.0")
        self.ok(["--version", "0.1.0"])
        self.assert_installed("0.1.0")
        self.assertNotIn(self.server.prefix +
                         "/releases/latest/download/VERSION",
                         self.server.requests)

    def test_the_installed_script_runs_and_says_bash_n_is_happy(self):
        self.publish("0.1.0")
        self.ok()
        installed = os.path.join(self.root, "install.sh")
        subprocess.run(["bash", "-n", installed], check=True)
        out = self.run_script(["--help"], script=installed)
        self.assertEqual(0, out.returncode, out.stderr)

    def test_the_same_text_is_installed_from_a_file_and_from_a_pipe(self):
        self.publish("0.1.0")
        self.ok()
        with open(os.path.join(self.root, "install.sh")) as f:
            from_file = f.read()
        shutil.rmtree(os.path.join(self.home, ".local"))
        with open(SCRIPT) as f:
            out = self.run_script(stdin=f.read())
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_installed("0.1.0")
        with open(os.path.join(self.root, "install.sh")) as f:
            self.assertEqual(from_file, f.read())

    def test_the_installed_copy_installs_the_same_text_again(self):
        self.publish("0.1.0")
        self.ok()
        installed = os.path.join(self.root, "install.sh")
        with open(installed) as f:
            first = f.read()
        self.publish("0.2.0")
        out = self.run_script(script=installed)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_installed("0.2.0")
        with open(installed) as f:
            self.assertEqual(first, f.read())

    # Choice: one line, no change to the shell's files.
    def test_a_path_without_local_bin_gets_one_line(self):
        self.publish("0.1.0")
        out = self.ok(PATH=self.fakebin + ":/usr/bin:/bin")
        self.assertIn('export PATH="$HOME/.local/bin:$PATH"', out.stdout)
        shutil.rmtree(os.path.join(self.home, ".local"))
        out = self.ok(PATH=os.path.join(self.home, ".local/bin") + ":" +
                      self.fakebin + ":/usr/bin:/bin")
        self.assertNotIn("export PATH", out.stdout)

    # Choice: names only; installing is the user's.
    def test_missing_system_libraries_are_named(self):
        self.fake("ldd", FAKE_LDD)
        self.publish("0.1.0")
        out = self.ok(
            FAKE_LDD_CHROME="\\tlibnss3.so => not found\\n"
                            "\\tlibc.so.6 => /lib/libc.so.6 (0x1)\\n",
            FAKE_LDD_CLIENT="/x/libphi_client.so: /lib/libstdc++.so.6: "
                            "version `GLIBCXX_3.4.30' not found (required "
                            "by /x/libphi_client.so)\\n")
        self.assert_installed("0.1.0")
        self.assertIn("libnss3.so", out.stdout)
        self.assertIn("libstdc++.so.6 (GLIBCXX_3.4.30)", out.stdout)
        self.assertIn("will not start until", out.stdout)
        self.assertNotIn("libc.so.6", out.stdout)

    def test_no_missing_library_line_when_none_is_missing(self):
        self.fake("ldd", FAKE_LDD)
        self.publish("0.1.0")
        out = self.ok()
        self.assertNotIn("will not start", out.stdout)

    # Windows: phi-installer.nsi:1527-1530 (only what the installer owns).
    def test_a_foreign_file_at_the_link_is_left_alone(self):
        self.publish("0.1.0")
        os.makedirs(os.path.dirname(self.link))
        with open(self.link, "w") as f:
            f.write("mine\n")
        out = self.ok()
        with open(self.link) as f:
            self.assertEqual("mine\n", f.read())
        self.assertIn("left alone", out.stdout + out.stderr)

    def test_a_temporary_link_left_by_a_killed_run_is_replaced(self):
        self.publish("0.1.0")
        os.makedirs(os.path.dirname(self.link))
        os.symlink("/nowhere", os.path.join(os.path.dirname(self.link),
                                            ".tmp-phi-browser"))
        self.ok()
        self.assert_installed("0.1.0")
        self.assertEqual(["phi-browser"],
                         os.listdir(os.path.dirname(self.link)))

    def test_dry_run_downloads_only_the_version_line_and_changes_nothing(self):
        self.publish("0.1.0")
        out = self.ok(["--dry-run"])
        self.assertIn("0.1.0", out.stdout)
        self.assertEqual({}, self.tree())
        self.assertEqual(
            [self.server.prefix + "/releases/latest/download/VERSION"],
            self.server.requests)

    # The failure line: Linux-differs: a clear failure line; Choice: the
    # wording.
    def test_a_bad_latest_line_is_refused(self):
        for line in (b"", b"latest\n", b"0.1\n", b"../../x\n"):
            with self.subTest(line=line):
                self.server.files[self.server.prefix +
                                  "/releases/latest/download/VERSION"] = line
                out = self.fails()
                self.assertIn("Installation failed:", out.stderr)
                self.assertFalse(os.path.exists(
                    os.path.join(self.root, "versions")))


class UpgradeTest(InstallTestBase):
    # Linux-differs: update = a new version directory and the switch, in
    # force at the next start; Choice: keep the previous version and any
    # version in use.
    def test_an_upgrade_switches_current_and_keeps_the_previous(self):
        self.install("0.1.0")
        out = self.install("0.2.0")
        self.assert_installed("0.2.0")
        self.assertEqual(["0.1.0", "0.2.0"], self.versions())
        self.assertEqual("0.1.0", self.state()["previous"])
        self.assertIn("next start", out.stdout)

    def test_older_versions_than_the_previous_are_removed(self):
        for v in ("0.1.0", "0.2.0", "0.3.0"):
            self.install(v)
        self.assert_installed("0.3.0")
        self.assertEqual(["0.2.0", "0.3.0"], self.versions())

    def test_a_version_in_use_is_not_removed(self):
        self.install("0.1.0")
        p = self.run_chrome("0.1.0")
        self.install("0.2.0")
        out = self.install("0.3.0")
        self.assert_installed("0.3.0")
        self.assertEqual(["0.1.0", "0.2.0", "0.3.0"], self.versions())
        self.assertIn("0.1.0", out.stdout)
        self.assertIn("pid %d" % p.pid, out.stdout)
        os.killpg(p.pid, signal.SIGKILL)
        p.wait(WAIT_LIMIT)
        self.install("0.4.0")
        self.assertEqual(["0.3.0", "0.4.0"], self.versions())

    def test_the_running_version_keeps_running_through_an_upgrade(self):
        self.install("0.1.0")
        p = self.run_chrome("0.1.0")
        self.install("0.2.0")
        self.assertIsNone(p.poll())
        self.assert_installed("0.2.0")

    def test_running_it_again_only_repairs(self):
        self.install("0.1.0")
        self.install("0.2.0")
        self.server.requests.clear()
        for path in (os.path.join(self.root, "current"),
                     os.path.join(self.root, "phi-browser"),
                     os.path.join(self.root, "install.sh"), self.link):
            os.remove(path)
        out = self.ok()
        self.assert_installed("0.2.0")
        self.assertIn("repairing", out.stdout)
        # The version line and the small checksum file (Linux-differs: a
        # changed package of the installed version is fetched), never the
        # tarball.
        self.assertEqual(
            [self.server.prefix + "/releases/latest/download/VERSION",
             self.server.prefix + "/releases/download/v0.2.0/" +
             tarball_name("0.2.0") + ".sha256"],
            self.server.requests)
        # The previous version survives a repair run.
        self.assertEqual(["0.1.0", "0.2.0"], self.versions())
        self.assertEqual("0.1.0", self.state()["previous"])

    def test_a_damaged_version_directory_is_replaced(self):
        self.install("0.1.0")
        os.remove(os.path.join(self.root, "versions/0.1.0/chrome"))
        self.ok()
        self.assert_installed("0.1.0")
        self.assertTrue(any(r.endswith(".tar.gz")
                            for r in self.server.requests[3:]))

    # Windows: phi-installer.nsi:43-45 (no silent downgrade); Choice:
    # downgrade only with an explicit --version.
    def test_an_older_latest_does_not_downgrade(self):
        self.install("0.2.0")
        self.publish("0.1.0")
        before = self.tree()
        out = self.ok()
        self.assertIn("--version 0.1.0", out.stdout)
        self.assertEqual(before, self.tree())
        self.assert_installed("0.2.0")

    # Windows: phi-installer.nsi:43-45; Choice: the line about the user's
    # data.
    def test_an_explicit_older_version_downgrades_with_a_warning(self):
        self.install("0.2.0")
        self.publish("0.1.0", latest=False)
        out = self.ok(["--version", "0.1.0"])
        self.assert_installed("0.1.0")
        self.assertEqual("0.2.0", self.state()["previous"])
        self.assertIn("downgrade", out.stdout)
        self.assertIn(os.path.join(self.home, ".config/phi-browser"),
                      out.stdout)

    def test_versions_compare_as_numbers(self):
        self.install("0.9.0")
        self.install("0.10.0")
        self.assert_installed("0.10.0")
        self.publish("0.9.0")
        self.ok()
        self.assert_installed("0.10.0")


def build_extra(version, build, vm_test=False):
    """A package's BUILD file (make_package.py writes the build number),
    and VM_TEST when |vm_test|: a package of |version| told apart from
    another of the same version."""
    extra = {version + "/BUILD": ("%s\n" % build).encode()}
    if vm_test:
        extra[version + "/VM_TEST"] = b"This is a VM test build.\n"
    return extra


class ChangedPackageTest(InstallTestBase):
    # Linux-differs: install.sh fetches a changed package of the installed
    # version; Choice: the record and the wording.
    def tarball_path(self, version):
        return "%s/releases/download/v%s/%s" % (
            self.server.prefix, version, tarball_name(version))

    def build_of(self, version):
        with open(os.path.join(self.root, "versions", version,
                               "BUILD")) as f:
            return f.read().strip()

    def test_a_changed_package_of_the_installed_version_replaces_it(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8, vm_test=True))
        self.server.requests.clear()
        out = self.ok(["--version", "0.1.1"], PATH=self.with_bin())
        self.assert_installed("0.1.1")
        self.assertEqual("8", self.build_of("0.1.1"))
        self.assertIn(self.tarball_path("0.1.1"), self.server.requests)
        self.assertEqual(["0.1.1"], self.versions())
        self.assert_ends(
            out.stdout, VM_TEST_LINE,
            "Phi Browser 0.1.1 (build 7) was replaced by build 8 "
            "successfully.",
            "Start it with: phi-browser")

    # The plain "newest" form.
    def test_the_newest_form_replaces_a_changed_package_too(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        out = self.ok(PATH=self.with_bin())
        self.assertEqual("8", self.build_of("0.1.1"))
        self.assertIn("Phi Browser 0.1.1 (build 7) was replaced by build 8 "
                      "successfully.", out.stdout)

    # Packages without BUILD.
    def test_without_build_numbers_the_line_says_another_package(self):
        self.publish("0.1.1", icon_tag="icon-1")
        self.ok()
        self.publish("0.1.1", icon_tag="icon-2")
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(
            out.stdout,
            "Phi Browser 0.1.1 was replaced by another package of it "
            "successfully.",
            "Start it with: phi-browser")

    def test_the_same_package_fetches_only_the_checksum_file(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        before = self.tree()
        self.server.requests.clear()
        out = self.ok(["--version", "0.1.1"], PATH=self.with_bin())
        self.assertEqual([self.tarball_path("0.1.1") + ".sha256"],
                         self.server.requests)
        self.assertEqual(before, self.tree())
        self.assert_ends(
            out.stdout,
            "Phi Browser 0.1.1 was already installed; nothing to update.",
            "Start it with: phi-browser")

    # Choice: fetch once and write the record.
    def test_a_copy_without_the_record_is_fetched_once(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        os.remove(os.path.join(self.root, "versions/0.1.1/.package-sha256"))
        self.server.requests.clear()
        out = self.ok(PATH=self.with_bin())
        self.assertIn(self.tarball_path("0.1.1"), self.server.requests)
        self.assert_installed("0.1.1")
        self.assertIn("Phi Browser 0.1.1 was reinstalled successfully.",
                      out.stdout)
        self.server.requests.clear()
        out = self.ok(PATH=self.with_bin())
        self.assertNotIn(self.tarball_path("0.1.1"), self.server.requests)
        self.assertIn("nothing to update", out.stdout)

    # Phi running from the version whose package
    # changed is not touched (exit code 2, as the uninstall).
    def test_a_running_version_is_not_replaced(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        p = self.run_chrome("0.1.1")
        before = self.tree()
        self.server.requests.clear()
        out = self.run_script(["--version", "0.1.1"])
        self.assertEqual(2, out.returncode, out.stdout + out.stderr)
        self.assertIn("pid %d" % p.pid, out.stderr)
        self.assertIn("quit Phi Browser, then run the command again",
                      out.stderr)
        self.assertNotIn(self.tarball_path("0.1.1"), self.server.requests)
        self.assertEqual(before, self.tree())
        self.assertEqual("7", self.build_of("0.1.1"))
        self.assertIsNone(p.poll())

    # Without the record nothing tells
    # whether the package changed; while it runs, it is not fetched.
    def test_a_running_copy_without_the_record_is_not_fetched(self):
        self.publish("0.1.1")
        self.ok()
        os.remove(os.path.join(self.root, "versions/0.1.1/.package-sha256"))
        self.run_chrome("0.1.1")
        before = self.tree()
        self.server.requests.clear()
        out = self.run_script()
        self.assertEqual(2, out.returncode, out.stdout + out.stderr)
        self.assertNotIn(self.tarball_path("0.1.1"), self.server.requests)
        self.assertEqual(before, self.tree())

    # Another version running is no reason to refuse.
    def test_an_older_running_version_does_not_stop_it(self):
        self.install("0.1.0")
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        p = self.run_chrome("0.1.0")
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        self.ok()
        self.assertEqual("8", self.build_of("0.1.1"))
        self.assertEqual(["0.1.0", "0.1.1"], self.versions())
        self.assertIsNone(p.poll())

    # The previous version, whose package
    # changed, is fetched again when it is chosen by --version.
    def test_a_downgrade_to_a_changed_previous_version_fetches_it(self):
        self.publish("0.1.0", extra=build_extra("0.1.0", 7))
        self.ok()
        self.install("0.2.0")
        self.publish("0.1.0", latest=False, extra=build_extra("0.1.0", 8))
        out = self.ok(["--version", "0.1.0"], PATH=self.with_bin())
        self.assert_installed("0.1.0")
        self.assertEqual("8", self.build_of("0.1.0"))
        self.assertIn("Phi Browser was changed from 0.2.0 back to 0.1.0 "
                      "successfully.", out.stdout)

    # A failed replacement keeps the installed copy.
    def test_a_damaged_new_package_keeps_the_installed_one(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        before = self.tree()
        body = tarball("0.1.1", extra=build_extra("0.1.1", 8))
        self.publish("0.1.1", body=body[:len(body) // 2],
                     sha="%s  %s\n" % (hashlib.sha256(body).hexdigest(),
                                       tarball_name("0.1.1")))
        out = self.fails()
        self.assertIn("Phi Browser 0.1.1 is still installed", out.stderr)
        self.assertEqual(before, self.tree())

    def fake_mv_failing(self, *sources):
        """An mv that fails when its source path contains one of
        |sources|; every other call goes to the real mv."""
        cases = "\n".join('  *"%s") echo "mv: failed" >&2; exit 1 ;;' % s
                          for s in sources)
        self.fake("mv", '#!/bin/bash\nargs=("$@")\n'
                  'src=${args[${#args[@]}-2]}\ncase $src in\n'
                  '%s\nesac\nexec %s "$@"\n' % (cases, shutil.which("mv")))

    # The new copy cannot be moved in; the installed one
    # is put back.
    def test_a_failed_move_puts_the_installed_copy_back(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        before = self.tree()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        self.fake_mv_failing("/unpack/0.1.1")
        out = self.fails()
        self.assertIn("Phi Browser 0.1.1 is still installed", out.stderr)
        self.assertEqual(before, self.tree())

    # When even the way back fails, the installed copy is
    # not deleted with the staging directory, and the line says where it is.
    def test_a_failed_way_back_keeps_the_installed_copy(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        self.fake_mv_failing("/unpack/0.1.1", "/replaced")
        out = self.fails()
        kept = [d for d in os.listdir(self.root)
                if d.startswith(".staging-") and os.path.isfile(
                    os.path.join(self.root, d, "replaced/BUILD"))]
        self.assertEqual(1, len(kept), out.stderr)
        self.assertIn(os.path.join(self.root, kept[0], "replaced"),
                      out.stderr)
        with open(os.path.join(self.root, kept[0], "replaced/BUILD")) as f:
            self.assertEqual("7\n", f.read())

    # A checksum file that cannot be fetched leaves no
    # temporary file behind.
    def test_a_missing_checksum_leaves_no_temporary_file(self):
        path = self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        before = self.tree()
        del self.server.files[path + ".sha256"]
        out = self.fails()
        self.assertIn("cannot download", out.stderr)
        self.assertEqual(before, self.tree())
        # wget writes its output file also when the request fails.
        if shutil.which("wget"):
            out = self.fails(PATH=self.tools_path(["curl"]))
            self.assertIn("cannot download", out.stderr)
            self.assertEqual(before, self.tree())

    # A download root made before this change (the
    # tarball and its one-line .sha256, nothing else) still installs, and
    # the record is written from that .sha256.
    def test_the_record_is_the_published_checksum(self):
        path = self.publish("0.1.1")
        self.ok()
        sha = self.server.files[path + ".sha256"].decode().split()[0]
        with open(os.path.join(self.root,
                               "versions/0.1.1/.package-sha256")) as f:
            self.assertEqual(sha + "\n", f.read())

    # A dry run is as before: only the version line is
    # fetched (no checksum) and nothing changes.
    def test_dry_run_with_the_version_installed_changes_nothing(self):
        self.publish("0.1.1", extra=build_extra("0.1.1", 7))
        self.ok()
        self.publish("0.1.1", extra=build_extra("0.1.1", 8))
        before = self.tree()
        self.server.requests.clear()
        self.ok(["--dry-run"])
        self.assertEqual(before, self.tree())
        self.assertEqual(
            [self.server.prefix + "/releases/latest/download/VERSION"],
            self.server.requests)


# A tar that, when it unpacks, either fails as on a full disk or unpacks and
# then waits to be killed; listing goes to the real tar.
FAKE_TAR = """#!/bin/sh
case " $* " in
  *" -xzf "*)
    if [ "$FAKE_TAR" = full ]; then
      for last in "$@"; do :; done
      echo partial > "$last/partial"
      echo "tar: chrome: Cannot write: No space left on device" >&2
      exit 2
    fi
    %s "$@" || exit
    : > "$FAKE_TAR_MARK"
    exec sleep %d
    ;;
esac
exec %s "$@"
""" % (shutil.which("tar"), WAIT_LIMIT * 4, shutil.which("tar"))


class NeverHalfDoneTest(InstallTestBase):
    # Choice: staging in the root, rename, flock; the checksum:
    # Linux-differs: SHA-256 only.
    """0.1.0 is installed; every way 0.2.0 can fail leaves 0.1.0 as it was."""

    def setUp(self):
        super().setUp()
        self.publish("0.1.0")
        self.ok()
        self.before = self.tree()
        self.server.requests.clear()

    def assert_unchanged(self, allow_staging=False):
        after = self.tree()
        if allow_staging:
            after = {k: v for k, v in after.items()
                     if not k.startswith(".local/share/phi-browser/.staging-")}
        self.assertEqual(self.before, after)
        if allow_staging:
            self.assertEqual("versions/0.1.0", self.current())
        else:
            self.assert_installed("0.1.0")

    def assert_fails_unchanged(self, needle, args=(), **extra):
        out = self.fails(args, **extra)
        self.assertIn(needle, out.stderr)
        self.assert_unchanged()
        return out

    def test_a_missing_tarball(self):
        self.server.files[self.server.prefix +
                          "/releases/latest/download/VERSION"] = b"0.2.0\n"
        self.assert_fails_unchanged("cannot download")

    def test_a_missing_checksum_file(self):
        self.publish("0.2.0", sha=False)
        self.assert_fails_unchanged("cannot download")

    def test_a_cut_download(self):
        path = self.publish("0.2.0")
        self.server.behaviour[path] = "half"
        self.fails()
        self.assert_unchanged()

    def test_a_wrong_checksum(self):
        body = tarball("0.2.0")
        self.publish("0.2.0", body=body[:-1] + bytes([body[-1] ^ 1]),
                     sha="%s  %s\n" % (hashlib.sha256(body).hexdigest(),
                                       tarball_name("0.2.0")))
        self.assert_fails_unchanged("does not match its checksum")

    def test_a_checksum_file_of_another_shape(self):
        body = tarball("0.2.0")
        digest = hashlib.sha256(body).hexdigest()
        for sha in ("%s  other.tar.gz\n" % digest,
                    "%s\n" % digest,
                    "%s  %s\nmore\n" % (digest, tarball_name("0.2.0")),
                    "%s  /etc/passwd\n" % digest, ""):
            with self.subTest(sha=sha):
                self.publish("0.2.0", body=body, sha=sha)
                self.fails()
                self.assert_unchanged()

    def test_tarballs_of_another_shape(self):
        for kw, needle in (
                ({"extra": {"other/file": b"x"}}, "only a directory 0.2.0/"),
                ({"top": "0.2.1"}, "only a directory 0.2.0/"),
                ({"extra": {"0.2.0/../evil": b"x"}}, "outside its directory"),
                ({"extra": {"/0.2.0/abs": b"x"}}, "only a directory"),
                ({"drop": ("chrome",)}, "not a Phi Browser 0.2.0 package"),
                ({"drop": ("phi-browser",)}, "not a Phi Browser 0.2.0"),
                ({"drop": ("VERSION",)}, "not a Phi Browser 0.2.0"),
                ({"version_text": "0.2.1"}, "not a Phi Browser 0.2.0"),
                ({"body": b"not a tarball"}, "not a readable tar.gz")):
            with self.subTest(kw=kw):
                self.publish("0.2.0", **kw)
                self.assert_fails_unchanged(needle)
        self.assertFalse(os.path.exists(os.path.join(self.home, "evil")))

    # Choice: as make_package.py writes no links.
    def test_links_in_the_tarball_are_refused(self):
        # make_package.py refuses links, so a release tarball has none.
        for extra in ({"0.2.0/lib": ("symlink", "/etc")},
                      {"0.2.0/x": ("symlink", "../../..")}):
            with self.subTest(extra=extra):
                self.publish("0.2.0", extra=extra)
                self.assert_fails_unchanged("not a file or a directory")

    def test_a_full_disk_while_unpacking(self):
        self.fake("tar", FAKE_TAR)
        self.publish("0.2.0")
        self.assert_fails_unchanged("is the disk full", FAKE_TAR="full")

    def wait_for(self, check, what):
        deadline = time.time() + WAIT_LIMIT
        while time.time() < deadline:
            if check():
                return
            time.sleep(0.05)
        self.fail("timed out waiting for " + what)

    def staging_dirs(self):
        return [n for n in os.listdir(self.root) if n.startswith(".staging-")]

    def kill(self, p):
        os.killpg(p.pid, signal.SIGKILL)
        p.wait(WAIT_LIMIT)

    def assert_next_run_cleans_up(self):
        self.assertTrue(self.staging_dirs())
        self.assert_unchanged(allow_staging=True)
        self.server.behaviour.clear()
        fake_tar = os.path.join(self.fakebin, "tar")
        if os.path.exists(fake_tar):
            os.remove(fake_tar)
        self.ok()
        self.assert_installed("0.2.0")
        self.assertEqual([], self.staging_dirs())

    def test_killed_while_downloading(self):
        path = self.publish("0.2.0")
        self.server.behaviour[path] = "hang"
        p = self.start_script()
        self.wait_for(self.server.hanging.is_set, "the download")
        self.kill(p)
        self.assert_next_run_cleans_up()

    def test_killed_while_unpacking(self):
        self.fake("tar", FAKE_TAR)
        mark = os.path.join(self.tmp, "unpacked")
        self.publish("0.2.0")
        p = self.start_script(FAKE_TAR_MARK=mark)
        self.wait_for(lambda: os.path.exists(mark), "the unpacking")
        self.kill(p)
        self.assert_next_run_cleans_up()

    def test_a_second_run_says_which_run_holds_the_lock(self):
        path = self.publish("0.2.0")
        self.server.behaviour[path] = "hang"
        first = self.start_script()
        self.wait_for(self.server.hanging.is_set, "the first run's download")
        during = self.tree()
        out = self.fails()
        self.assertIn("another install.sh run (pid %d" % first.pid,
                      out.stderr)
        self.assertIn(SCRIPT, out.stderr)
        self.assertEqual(during, self.tree())
        self.server.behaviour.clear()
        self.server.release.set()
        # The first run got half the bytes: its checksum fails, and it
        # leaves 0.1.0 as it was.
        first.wait(WAIT_LIMIT)
        self.assertNotEqual(0, first.returncode)
        self.assert_unchanged()
        self.ok()
        self.assert_installed("0.2.0")


class TruncatedScriptTest(InstallTestBase):
    # Linux-differs: curl | bash; Choice: the { ... } block.
    """bash reads a cut script to its end before it runs any of it: a cut at
    any byte runs nothing, asks the server for nothing, writes nothing."""

    def offsets(self, text):
        n = len(text)
        cuts = set(range(0, n, 97)) | set(range(max(0, n - 400), n))
        cuts |= {i + 1 for i, c in enumerate(text) if c == ord("\n")}
        # The whole text, and the whole text without its last newline, are
        # not cut.
        cuts -= {n, n - 1}
        return sorted(cuts)

    def test_a_cut_script_does_nothing(self):
        self.publish("0.1.0")
        with open(SCRIPT, "rb") as f:
            text = f.read()
        block = text.index(b"\n{\n") + 2
        for cut in self.offsets(text):
            out = subprocess.run(["bash", "-s"], input=text[:cut],
                                 env=self.env(), capture_output=True,
                                 timeout=30, cwd=self.tmp)
            if cut > block:
                self.assertNotEqual(0, out.returncode, "cut at %d" % cut)
            self.assertEqual({}, self.tree(), "cut at %d" % cut)
            self.assertEqual([], self.server.requests, "cut at %d" % cut)
        # The whole text does install.
        out = subprocess.run(["bash", "-s"], input=text, env=self.env(),
                             capture_output=True, timeout=60, cwd=self.tmp)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_installed("0.1.0")


class UninstallTest(InstallTestBase):
    # Windows: phi-installer.nsi:1361, 1471-1477 (data kept unless asked),
    # 1511-1526 (not while Phi runs; a silent run exits 2), 1527-1530 (only
    # what the installer put there); Linux-differs: any channel;
    # Choice: --purge, the AppArmor lines.
    def setUp(self):
        super().setUp()
        self.install("0.1.0")
        self.install("0.2.0")
        self.config = os.path.join(self.home, ".config")
        self.cache = os.path.join(self.home, ".cache")
        for top in (self.config, self.cache):
            for name in ("phi-browser", "phi-browser-canary"):
                os.makedirs(os.path.join(top, name, "Default"))
        self.server.requests.clear()

    def data_left(self):
        return sorted(os.path.relpath(os.path.join(top, name), self.home)
                      for top in (self.config, self.cache)
                      for name in os.listdir(top))

    def test_uninstall_removes_the_program_and_keeps_the_data(self):
        out = self.ok(["--uninstall"])
        self.assertFalse(os.path.lexists(self.root))
        self.assertFalse(os.path.lexists(self.link))
        self.assertEqual([".cache/phi-browser", ".cache/phi-browser-canary",
                          ".config/phi-browser", ".config/phi-browser-canary"],
                         self.data_left())
        self.assertIn("--purge", out.stdout)
        self.assertEqual([], self.server.requests)

    def test_purge_removes_this_channels_data_only(self):
        self.ok(["--uninstall", "--purge"])
        self.assertFalse(os.path.lexists(self.root))
        self.assertEqual([".cache/phi-browser-canary",
                          ".config/phi-browser-canary"], self.data_left())

    def test_purge_follows_chromiums_config_home(self):
        other = os.path.join(self.tmp, "chrome-config")
        os.makedirs(os.path.join(other, "phi-browser"))
        self.ok(["--uninstall", "--purge"], CHROME_CONFIG_HOME=other)
        self.assertEqual([], os.listdir(other))
        self.assertIn(".config/phi-browser", self.data_left())

    def test_canary_uninstall_leaves_release_alone(self):
        canary_root = os.path.join(self.home, ".local/share/phi-browser-canary")
        os.makedirs(os.path.join(canary_root, "versions/0.1.0"))
        with open(os.path.join(canary_root, "install-state"), "w") as f:
            f.write("version=0.1.0\nchannel=canary\narch=x86_64\nprevious=\n")
        canary_link = os.path.join(self.home, ".local/bin/phi-browser-canary")
        os.symlink(os.path.join(canary_root, "phi-browser"), canary_link)
        before = self.tree(self.root)
        self.ok(["--uninstall", "--channel", "canary", "--purge"])
        self.assertFalse(os.path.lexists(canary_root))
        self.assertFalse(os.path.lexists(canary_link))
        self.assertEqual(before, self.tree(self.root))
        self.assert_installed("0.2.0")
        self.assertEqual([".cache/phi-browser", ".config/phi-browser"],
                         self.data_left())

    def test_nothing_installed_is_said_and_is_no_error(self):
        self.ok(["--uninstall"])
        out = self.ok(["--uninstall"])
        self.assertIn("not installed", out.stdout)

    def test_a_foreign_link_is_left_alone(self):
        os.remove(self.link)
        os.symlink("/usr/bin/true", self.link)
        self.ok(["--uninstall"])
        self.assertEqual("/usr/bin/true", os.readlink(self.link))
        self.assertFalse(os.path.lexists(self.root))

    def test_a_directory_that_is_not_ours_is_left_alone(self):
        self.ok(["--uninstall"])
        os.makedirs(self.root)
        with open(os.path.join(self.root, "notes.txt"), "w") as f:
            f.write("mine\n")
        before = self.tree()
        out = self.fails(["--uninstall"])
        self.assertIn("left alone", out.stderr)
        self.assertEqual(before, self.tree())

    # Choice: a root that holds only our names.
    def test_what_a_failed_first_install_left_is_removed(self):
        self.ok(["--uninstall"])
        self.publish("0.3.0", sha=False)
        self.fails()
        os.makedirs(os.path.join(self.root, ".staging-killed/unpack"))
        self.assertTrue(os.path.exists(os.path.join(self.root, ".lock")))
        self.ok(["--uninstall"])
        self.assertFalse(os.path.lexists(self.root))

    def test_a_running_browser_stops_the_uninstall(self):
        p = self.run_chrome("0.2.0")
        before = self.tree()
        out = self.run_script(["--uninstall", "--purge"])
        self.assertEqual(2, out.returncode, out.stderr)
        self.assertIn("pid %d" % p.pid, out.stderr)
        self.assertEqual(before, self.tree())

    def test_a_running_older_version_stops_it_too(self):
        p = self.run_chrome("0.1.0")
        out = self.run_script(["--uninstall"])
        self.assertEqual(2, out.returncode, out.stderr)
        self.assertIn("pid %d" % p.pid, out.stderr)
        self.assert_installed("0.2.0")

    # Choice: print the sudo lines, run none.
    def test_an_apparmor_profile_gets_two_commands_and_none_is_run(self):
        sysroot = os.path.join(self.tmp, "sys")
        os.makedirs(os.path.join(sysroot, "etc/apparmor.d"))
        profile = os.path.join(sysroot, "etc/apparmor.d/phi-browser")
        with open(profile, "w") as f:
            f.write("profile phi-browser {}\n")
        self.fake("sudo", "#!/bin/sh\necho SUDO-RAN >&2\nexit 9\n")
        out = self.ok(["--uninstall"], PHI_BROWSER_TEST_SYSROOT=sysroot)
        self.assertIn("sudo apparmor_parser -R /etc/apparmor.d/phi-browser",
                      out.stdout)
        self.assertIn("sudo rm /etc/apparmor.d/phi-browser", out.stdout)
        self.assertNotIn("SUDO-RAN", out.stderr)
        self.assertTrue(os.path.exists(profile))

    def test_no_apparmor_lines_without_a_profile(self):
        out = self.ok(["--uninstall"],
                      PHI_BROWSER_TEST_SYSROOT=os.path.join(self.tmp, "none"))
        self.assertNotIn("apparmor", out.stdout)

    def test_dry_run_uninstall_changes_nothing(self):
        before = self.tree()
        out = self.ok(["--uninstall", "--purge", "--dry-run"])
        self.assertIn(self.root, out.stdout)
        self.assertEqual(before, self.tree())

    def test_uninstall_needs_no_download_tool_or_supported_machine(self):
        self.fake("uname", FAKE_UNAME)
        self.fake("getconf", FAKE_GETCONF)
        self.ok(["--uninstall"], FAKE_UNAME_M="riscv64", FAKE_GLIBC="")
        self.assertFalse(os.path.lexists(self.root))

    def test_uninstall_is_refused_as_root(self):
        self.fake("id", FAKE_ID)
        out = self.fails(["--uninstall"], FAKE_UID="0")
        self.assertIn("not as root", out.stderr)
        self.assert_installed("0.2.0")

# The Desktop Entry Specification 1.5, "The Exec key": an argument (the
# program included) that holds one of these must be quoted.
EXEC_RESERVED = " \t\n\"'\\><~|&;$*?#()`"


def exec_value(path):
    """The Exec value of an entry whose program is |path|, written by hand
    from the Desktop Entry Specification ("The Exec key"): the path as it
    is when it holds no reserved character, otherwise in double quotes with
    '"', '`', '$' and '\' escaped by a backslash (then the string rules
    double each backslash); '%' doubled in both forms."""
    if not any(c in EXEC_RESERVED for c in path):
        return "%s %%U" % path.replace("%", "%%")
    quoted = ""
    for c in path:
        if c in '"`$\\':
            quoted += "\\" + c
        elif c == "%":
            quoted += "%%"
        else:
            quoted += c
    return '"%s" %%U' % quoted.replace("\\", "\\\\")


def xdg_utils_program(exec_line_value):
    """The program xdg-utils reads from an Exec value: its first
    whitespace-separated word (xdg-settings desktop_file_to_binary and
    first_word, xdg-utils 1.1.3 /usr/bin/xdg-settings:152-156, 190-222),
    which it then looks up with which."""
    return exec_line_value.split()[0]


def exec_program(path):
    """The program part of exec_value(path), without the %U: what every
    Exec line of the entry starts with."""
    return exec_value(path)[:-len(" %U")]


class DesktopTest(InstallTestBase):
    # Choice: the entry and the icons under ~/.local/share, Exec the
    # launcher's absolute path, written beside and renamed, the cache tools
    # when they exist, --no-desktop, uninstall removes this channel's files
    # only.
    ICONS = [rel for _, rel in desktop_entry.icons("release")]

    def icon(self, rel):
        return os.path.join(self.home, ".local/share/icons", rel)

    def read(self, path):
        with open(path) as f:
            return f.read()

    def entry_keys(self, path=None, group="[Desktop Entry]"):
        """{key: value} of one group of the entry (the main one unless
        |group| names another)."""
        found, current = {}, None
        for line in self.read(path or self.entry).splitlines():
            if line.startswith("["):
                current = line
            elif line and current == group:
                key, value = line.split("=", 1)
                found[key] = value
        return found

    def refreshed(self):
        if not os.path.exists(self.refresh_log):
            return []
        return self.read(self.refresh_log).splitlines()

    def leftovers(self):
        """Temporary files of ours left anywhere under ~/.local/share."""
        found = []
        for top in (self.apps, self.icons):
            for dirpath, _, names in os.walk(top):
                found += [os.path.join(dirpath, n) for n in names
                          if n.startswith(".")]
        return found

    def assert_desktop(self, tag="icon-1", launcher=None):
        launcher = launcher or os.path.join(self.root, "phi-browser")
        keys = self.entry_keys()
        self.assertEqual(exec_value(launcher), keys["Exec"])
        program = exec_program(launcher)
        package = desktop_entry.entry_text("release")
        self.assertEqual(package.replace("@@PHI_LAUNCHER@@", program),
                         self.read(self.entry))
        self.assertEqual(0o644, os.stat(self.entry).st_mode & 0o777)
        for rel in self.ICONS:
            source = desktop_entry.icons("release")[self.ICONS.index(rel)][0]
            self.assertEqual("%s %s\n" % (tag, source),
                             self.read(self.icon(rel)), rel)
            self.assertEqual(0o644, os.stat(self.icon(rel)).st_mode & 0o777)
        self.assertEqual([], self.leftovers())

    def test_a_fresh_install_adds_the_entry_and_the_icons(self):
        out = self.install("0.1.0")
        self.assert_installed("0.1.0")
        self.assert_desktop()
        self.assertEqual("Phi", self.entry_keys()["Name"])
        # No icon cache was there: none is made (xdg-icon-resource's rule).
        self.assertEqual(["update-desktop-database -q " + self.apps],
                         self.refreshed())
        self.assertFalse(os.path.exists(os.path.join(self.icons,
                                                     "icon-theme.cache")))
        self.assertIn("applications menu", out.stdout)

    # xdg-icon-resource (xdg-utils, the tool Chromium's packages run,
    # chrome/installer/linux/common/postinst.include:1-12), its
    # update_icon_database: touch the theme directory; refresh the icon
    # cache only when there is one, with -f -t.
    def test_an_existing_icon_cache_is_refreshed(self):
        os.makedirs(self.icons)
        with open(os.path.join(self.icons, "icon-theme.cache"), "w") as f:
            f.write("old")
        os.utime(self.icons, (1, 1))
        self.install("0.1.0")
        self.assertEqual(
            ["update-desktop-database -q " + self.apps,
             "gtk-update-icon-cache -q -f -t " + self.icons],
            self.refreshed())
        self.assertGreater(os.stat(self.icons).st_mtime, 1)

    def test_exec_names_the_launcher_by_its_absolute_path(self):
        # A desktop session's PATH need not hold ~/.local/bin.
        self.install("0.1.0")
        self.assertTrue(self.entry_keys()["Exec"].startswith(
            '%s/' % self.home))

    def test_xdg_utils_finds_the_launcher_in_every_exec_line(self):
        # Choice (xdg-utils' rule, no Mac counterpart): xdg-settings maps
        # the entry to its program by the first word of Exec; a quote in
        # front of it is not a file, so "set default-web-browser" exits 2
        # and "check" never says yes.
        self.assertFalse(any(c in EXEC_RESERVED for c in self.home))
        self.install("0.1.0")
        launcher = os.path.join(self.root, "phi-browser")
        for group in ("[Desktop Entry]", "[Desktop Action new-window]",
                      "[Desktop Action new-private-window]"):
            with self.subTest(group=group):
                program = xdg_utils_program(
                    self.entry_keys(group=group)["Exec"])
                self.assertEqual(launcher, program)
                self.assertTrue(os.path.isfile(program))
                self.assertTrue(os.access(program, os.X_OK))

    def test_no_association_for_audio_video_or_text_is_written(self):
        # Linux-differs: GNOME offered Phi as the
        # Music and the Video application. The install's only association
        # is the entry's MimeType (it writes no mimeapps.list); none of
        # these is in it.
        self.install("0.1.0")
        claimed = self.entry_keys()["MimeType"].split(";")
        for mime in ("audio/ogg", "video/ogg", "video/webm", "text/plain",
                     "text/javascript"):
            self.assertNotIn(mime, claimed)
        self.assertIn("text/html", claimed)
        written = [os.path.join(d, n) for d, _, names in os.walk(self.home)
                   for n in names if n.endswith(("mimeapps.list",
                                                 "defaults.list"))]
        self.assertEqual([], written)

    # Choice (from xdg-utils' rule, no Mac counterpart): "xdg-settings set
    # default-web-browser" asks for these types (xdg-utils 1.1.3
    # /usr/bin/xdg-settings:1039-1042, GNOME 3 :868-872). For each,
    # fix_local_desktop_file (:558-591) reads our file's "^MimeType="
    # line and, unless the value matches one of the patterns at :570,
    # rewrites the file with MimeType at its end (in the last Desktop
    # Action group) and sleeps 4 seconds.
    XDG_SETTINGS_TYPES = ("text/html", "x-scheme-handler/http",
                          "x-scheme-handler/https", "x-scheme-handler/about",
                          "x-scheme-handler/unknown")

    @staticmethod
    def xdg_settings_matches(mimetypes, mime):
        """fix_local_desktop_file's case at :570, its four patterns:
        $MIME\\;*|*\\;$MIME\\;*|*\\;$MIME\\;|*\\;$MIME
        (written out here so that the check runs also where no
        /usr/bin/xdg-settings is installed)."""
        return (mimetypes.startswith(mime + ";")
                or (";" + mime + ";") in mimetypes
                or mimetypes.endswith(";" + mime + ";")
                or mimetypes.endswith(";" + mime))

    def test_the_xdg_settings_match_sees_what_it_is_meant_to_see(self):
        match = self.xdg_settings_matches
        self.assertTrue(match("a/b;c/d;", "a/b"))
        self.assertTrue(match("x/y;a/b;c/d;", "a/b"))
        self.assertTrue(match("x/y;a/b;", "a/b"))
        self.assertTrue(match("x/y;a/b", "a/b"))
        self.assertFalse(match("a/b", "a/b"))  # no ";": no pattern
        self.assertFalse(match("x/y;a/bc;", "a/b"))
        self.assertFalse(match("", "a/b"))

    def test_xdg_settings_finds_every_type_it_asks_for(self):
        self.install("0.1.0")
        mimetypes = self.entry_keys()["MimeType"]
        for mime in self.XDG_SETTINGS_TYPES:
            with self.subTest(mime=mime):
                self.assertTrue(self.xdg_settings_matches(mimetypes, mime),
                                mimetypes)

    def test_mime_type_is_in_the_main_group_before_any_action(self):
        self.install("0.1.0")
        self.assert_mime_type_in_the_main_group()

    def assert_mime_type_in_the_main_group(self):
        lines = self.read(self.entry).splitlines()
        mime_at = [i for i, line in enumerate(lines)
                   if line.startswith("MimeType=")]
        action_at = [i for i, line in enumerate(lines)
                     if line.startswith("[Desktop Action ")]
        self.assertEqual(1, len(mime_at))
        self.assertTrue(action_at)
        self.assertEqual("[Desktop Entry]", lines[0])
        self.assertLess(mime_at[0], action_at[0])

    @unittest.skipUnless(os.path.isfile("/usr/bin/xdg-settings"),
                         "no /usr/bin/xdg-settings")
    def test_xdg_settings_own_fix_leaves_the_installed_entry_alone(self):
        # The function itself, cut out of this machine's xdg-settings and
        # run on the throw-away HOME's file only: no "xdg-settings set", no
        # xdg-mime, nothing outside self.home. sleep is stubbed.
        with open("/usr/bin/xdg-settings") as f:
            script = f.read()
        start = script.index("\nfix_local_desktop_file()\n")
        end = script.index("\n}\n", start) + 3
        self.install("0.1.0")
        before = self.read(self.entry)
        shell = "sleep() { :; }\n%s\nfor m in %s; do " \
            "fix_local_desktop_file phi-browser.desktop $m || exit 1; " \
            "done\n" % (script[start:end], " ".join(self.XDG_SETTINGS_TYPES))
        env = dict(os.environ, HOME=self.home,
                   XDG_DATA_HOME=os.path.join(self.home, ".local/share"))
        subprocess.run(["sh", "-c", shell], env=env, check=True,
                       timeout=WAIT_LIMIT)
        self.assert_mime_type_in_the_main_group()
        self.assertEqual(before, self.read(self.entry))

    def test_a_home_with_a_space_keeps_the_quoted_exec(self):
        # Choice (the Desktop Entry Specification 1.5:
        # a path with a reserved character must be quoted); xdg-utils
        # cannot read it then (known limit).
        self.home = os.path.join(self.tmp, "my home")
        os.makedirs(self.home)
        self.root = os.path.join(self.home, ".local/share/phi-browser")
        self.link = os.path.join(self.home, ".local/bin/phi-browser")
        self.apps = os.path.join(self.home, ".local/share/applications")
        self.icons = os.path.join(self.home, ".local/share/icons/hicolor")
        self.entry = os.path.join(self.apps, "phi-browser.desktop")
        self.install("0.1.0")
        self.assertEqual(
            '"%s/.local/share/phi-browser/phi-browser" %%U' % self.home,
            self.entry_keys()["Exec"])
        self.assert_desktop()

    def test_the_actions_run_the_launcher_with_their_switch(self):
        # Mac's two Dock items as the entry's Actions.
        self.install("0.1.0")
        program = exec_program(os.path.join(self.root, "phi-browser"))
        self.assertEqual(
            {"Name": "New Window", "Exec": program + " --new-window"},
            self.entry_keys(group="[Desktop Action new-window]"))
        self.assertEqual(
            {"Name": "New Incognito Window",
             "Exec": program + " --incognito"},
            self.entry_keys(group="[Desktop Action new-private-window]"))

    def test_a_home_with_special_characters_is_quoted(self):
        # No backslash: tar -C unquotes one, so such a HOME cannot install
        # at all (the next test covers the backslash in Exec).
        self.home = os.path.join(self.tmp, 'my home $x "q" `b` 100%')
        os.makedirs(self.home)
        self.root = os.path.join(self.home, ".local/share/phi-browser")
        self.link = os.path.join(self.home, ".local/bin/phi-browser")
        self.apps = os.path.join(self.home, ".local/share/applications")
        self.icons = os.path.join(self.home, ".local/share/icons/hicolor")
        self.entry = os.path.join(self.apps, "phi-browser.desktop")
        self.install("0.1.0")
        self.assert_installed("0.1.0")
        self.assert_desktop()

    def test_every_special_character_of_exec_is_escaped(self):
        # The script's functions without its last line (which runs main).
        with open(SCRIPT) as f:
            text = f.read()
        self.assertTrue(text.endswith('\nmain "$@"; }\n'))
        text = text[:-len('main "$@"; }\n')] + "}\n"
        for path in ('/h/a b/$x/"q"/`c`/\\d/100%/\u00e9', "/plain/p"):
            with self.subTest(path=path):
                out = subprocess.run(
                    ["bash", "-c", text + 'phi_exec_arg "$1"', "x", path],
                    capture_output=True, text=True, timeout=30)
                self.assertEqual(0, out.returncode, out.stderr)
                self.assertEqual(exec_value(path), out.stdout + " %U")
        # Worked examples, independent of exec_value: plain where nothing
        # is reserved, '%' doubled in both forms.
        for path, want in (("/plain/p", "/plain/p"),
                           ("/plain/100%", "/plain/100%%"),
                           ("/h/a b/100%", '"/h/a b/100%%"'),
                           ("/h/x~y", '"/h/x~y"'),
                           ("/h/\u00e9-_.+,=:@", "/h/\u00e9-_.+,=:@")):
            with self.subTest(path=path):
                out = subprocess.run(
                    ["bash", "-c", text + 'phi_exec_arg "$1"', "x", path],
                    capture_output=True, text=True, timeout=30)
                self.assertEqual(0, out.returncode, out.stderr)
                self.assertEqual(want, out.stdout)

    def test_a_launcher_path_with_a_line_break_gets_no_entry(self):
        self.home = os.path.join(self.tmp, "two\nlines")
        os.makedirs(self.home)
        self.root = os.path.join(self.home, ".local/share/phi-browser")
        self.link = os.path.join(self.home, ".local/bin/phi-browser")
        out = self.install("0.1.0")
        self.assert_installed("0.1.0")
        self.assertFalse(os.path.lexists(os.path.join(
            self.home, ".local/share/applications")))
        self.assertIn("applications menu", out.stdout)

    def test_an_upgrade_from_a_version_without_the_entry_adds_it(self):
        self.publish("0.1.0", desktop=False)
        self.ok()
        self.assertFalse(os.path.lexists(self.apps))
        self.install("0.2.0")
        self.assert_desktop()

    def test_an_upgrade_rewrites_the_entry_and_the_icons(self):
        self.install("0.1.0")
        with open(self.entry, "a") as f:
            f.write("X-Changed=1\n")
        self.publish("0.2.0", icon_tag="icon-2")
        self.ok()
        self.assert_installed("0.2.0")
        self.assert_desktop(tag="icon-2")

    def test_temporary_files_of_a_killed_run_are_replaced(self):
        os.makedirs(self.apps)
        with open(os.path.join(self.apps, ".phi-browser.desktop.tmp"),
                  "w") as f:
            f.write("half")
        self.install("0.1.0")
        self.assert_desktop()

    def test_a_version_without_the_entry_leaves_the_installed_one(self):
        self.install("0.2.0")
        before = self.tree(os.path.join(self.home, ".local/share/icons"))
        entry = self.read(self.entry)
        self.publish("0.1.0", latest=False, desktop=False)
        self.ok(["--version", "0.1.0"])
        self.assert_installed("0.1.0")
        self.assertEqual(entry, self.read(self.entry))
        self.assertEqual(before, self.tree(
            os.path.join(self.home, ".local/share/icons")))

    def test_no_desktop_writes_nothing_of_the_desktop(self):
        out = self.install("0.1.0", ["--no-desktop"])
        self.assert_installed("0.1.0")
        self.assertFalse(os.path.lexists(self.apps))
        self.assertFalse(os.path.lexists(os.path.dirname(self.icons)))
        self.assertEqual([], self.refreshed())
        self.assertNotIn("applications menu", out.stdout)

    def test_no_desktop_leaves_an_earlier_entry_as_it_is(self):
        self.install("0.1.0")
        with open(self.entry, "a") as f:
            f.write("X-Mine=1\n")
        before = self.tree(os.path.join(self.home, ".local/share"))
        entry = self.read(self.entry)
        self.publish("0.2.0", icon_tag="icon-2")
        self.ok(["--no-desktop"])
        self.assert_installed("0.2.0")
        self.assertEqual(entry, self.read(self.entry))
        after = self.tree(os.path.join(self.home, ".local/share"))
        self.assertEqual({k: v for k, v in before.items()
                          if not k.startswith("phi-browser")},
                         {k: v for k, v in after.items()
                          if not k.startswith("phi-browser")})

    def test_no_desktop_goes_with_an_install_only(self):
        self.install("0.1.0")
        out = self.fails(["--uninstall", "--no-desktop"])
        self.assertIn("--no-desktop", out.stderr)
        self.assert_installed("0.1.0")
        self.assert_desktop()

    def test_dry_run_says_what_it_would_write(self):
        self.publish("0.1.0")
        out = self.ok(["--dry-run"])
        self.assertIn(self.entry, out.stdout)
        self.assertIn(self.icons, out.stdout)
        self.assertEqual({}, self.tree())
        out = self.ok(["--dry-run", "--no-desktop"])
        self.assertNotIn(self.entry, out.stdout)
        self.assertIn("applications menu", out.stdout)
        self.assertEqual({}, self.tree())

    def test_a_read_only_applications_directory_does_not_fail_the_install(
            self):
        os.makedirs(self.apps)
        os.chmod(self.apps, 0o555)
        self.addCleanup(os.chmod, self.apps, 0o755)
        out = self.install("0.1.0")
        self.assert_installed("0.1.0")
        self.assertEqual([], os.listdir(self.apps))
        self.assertIn("Could not add Phi Browser to the applications menu",
                      out.stdout)
        self.assertIn("is installed", out.stdout)
        self.assertEqual([], self.leftovers())

    def test_missing_refresh_tools_are_skipped_quietly(self):
        out = self.install("0.1.0", PATH=self.tools_path(
            ["update-desktop-database", "gtk-update-icon-cache"]))
        self.assert_installed("0.1.0")
        self.assert_desktop()
        self.assertEqual([], self.refreshed())
        self.assertEqual("", out.stderr)

    def test_failing_refresh_tools_say_nothing(self):
        os.makedirs(self.icons)
        with open(os.path.join(self.icons, "icon-theme.cache"), "w") as f:
            f.write("old")
        out = self.install("0.1.0", FAKE_REFRESH_FAIL="1")
        self.assert_installed("0.1.0")
        self.assert_desktop()
        self.assertEqual(2, len(self.refreshed()))
        self.assertNotIn("ALARM", out.stdout + out.stderr)

    def test_uninstall_removes_the_entry_and_the_icons(self):
        self.install("0.1.0")
        other = os.path.join(self.apps, "other.desktop")
        with open(other, "w") as f:
            f.write("[Desktop Entry]\n")
        with open(os.path.join(self.apps, ".phi-browser.desktop.tmp"),
                  "w") as f:
            f.write("half")
        os.remove(self.refresh_log)
        with open(os.path.join(self.icons, "icon-theme.cache"), "w") as f:
            f.write("old")
        out = self.ok(["--uninstall"])
        self.assertFalse(os.path.lexists(self.root))
        self.assertEqual(["other.desktop"], os.listdir(self.apps))
        for rel in self.ICONS:
            self.assertFalse(os.path.lexists(self.icon(rel)), rel)
        self.assertEqual(
            ["update-desktop-database -q " + self.apps,
             "gtk-update-icon-cache -q -f -t " + self.icons],
            self.refreshed())
        self.assertNotIn("default", out.stdout)

    def test_the_48_pixel_icon_is_installed_and_removed(self):
        self.install("0.1.0")
        self.assertIn("hicolor/48x48/apps/phi-browser.png",
                      [rel for rel in self.ICONS])
        self.assertTrue(os.path.isfile(self.icon(
            "hicolor/48x48/apps/phi-browser.png")))
        self.ok(["--uninstall"])
        self.assertFalse(os.path.lexists(self.icon(
            "hicolor/48x48/apps/phi-browser.png")))

    def test_an_update_from_a_version_without_it_adds_the_48_pixel_icon(self):
        old = "desktop/hicolor/48x48/apps/phi-browser.png"
        self.publish("0.1.0", drop=(old,))
        self.ok()
        icon = self.icon("hicolor/48x48/apps/phi-browser.png")
        self.assertFalse(os.path.lexists(icon))
        self.publish("0.2.0", icon_tag="icon-2")
        self.ok()
        self.assert_desktop(tag="icon-2")
        self.assertTrue(os.path.isfile(icon))

    def test_uninstall_of_a_version_without_the_48_pixel_icon(self):
        old = "desktop/hicolor/48x48/apps/phi-browser.png"
        self.publish("0.1.0", drop=(old,))
        self.ok()
        self.ok(["--uninstall"])
        for rel in self.ICONS:
            self.assertFalse(os.path.lexists(self.icon(rel)), rel)
        self.assertFalse(os.path.lexists(self.entry))

    def assert_installed_without(self, missing):
        self.publish("0.1.0", drop=("desktop/" + missing,))
        out = self.ok()
        self.assert_installed("0.1.0")
        self.assertTrue(os.path.isfile(self.entry), out.stdout)
        for rel in self.ICONS:
            self.assertEqual(rel != missing,
                             os.path.isfile(self.icon(rel)), rel)
        self.assertIn("Added Phi Browser to the applications menu",
                      out.stdout)
        self.assertNotIn("Could not add", out.stdout)
        self.assertEqual("", out.stderr)
        self.assertEqual([], self.leftovers())

    def test_a_package_without_the_48_pixel_icon_gets_the_rest(self):
        self.assert_installed_without("hicolor/48x48/apps/phi-browser.png")

    def test_a_package_without_the_scalable_icon_gets_the_rest(self):
        self.assert_installed_without("hicolor/scalable/apps/phi-browser.svg")

    def test_purge_removes_them_too(self):
        self.install("0.1.0")
        self.ok(["--uninstall", "--purge"])
        self.assertFalse(os.path.lexists(self.entry))
        self.assertFalse(os.path.lexists(self.icon(self.ICONS[0])))

    def test_uninstall_with_the_entry_already_gone(self):
        self.install("0.1.0")
        os.remove(self.entry)
        os.remove(self.icon(self.ICONS[2]))
        self.ok(["--uninstall"])
        self.assertFalse(os.path.lexists(self.root))
        for rel in self.ICONS:
            self.assertFalse(os.path.lexists(self.icon(rel)), rel)

    def test_dry_run_uninstall_names_the_entry_and_changes_nothing(self):
        self.install("0.1.0")
        before = self.tree()
        out = self.ok(["--uninstall", "--dry-run"])
        self.assertIn(self.entry, out.stdout)
        self.assertEqual(before, self.tree())

    def canary_files(self):
        """The canary channel's entry and icons, as its install would have
        written them; returns their tree."""
        os.makedirs(self.apps, exist_ok=True)
        with open(os.path.join(self.apps, "phi-browser-canary.desktop"),
                  "w") as f:
            f.write("[Desktop Entry]\nName=Phi Canary\n")
        for _, rel in desktop_entry.icons("canary"):
            os.makedirs(os.path.dirname(self.icon(rel)), exist_ok=True)
            with open(self.icon(rel), "w") as f:
                f.write("canary\n")
        return self.canary_tree()

    def canary_tree(self):
        return {k: v for k, v in self.tree(
            os.path.join(self.home, ".local/share")).items()
            if "phi-browser-canary" in k}

    def test_release_install_and_uninstall_leave_the_canary_files(self):
        before = self.canary_files()
        self.assertEqual(10, len(before))
        self.install("0.1.0")
        self.assert_desktop()
        self.assertEqual(before, self.canary_tree())
        self.ok(["--uninstall", "--purge"])
        self.assertEqual(before, self.canary_tree())

    def test_canary_uninstall_removes_the_canary_files_only(self):
        self.install("0.1.0")
        self.canary_files()
        canary_root = os.path.join(self.home,
                                   ".local/share/phi-browser-canary")
        os.makedirs(os.path.join(canary_root, "versions/0.1.0"))
        self.ok(["--uninstall", "--channel", "canary"])
        self.assertEqual({}, self.canary_tree())
        self.assert_installed("0.1.0")
        self.assert_desktop()

    def test_the_written_entry_passes_the_syntax_check(self):
        self.install("0.1.0")
        self.assertEqual([], desktop_entry_test.syntax_problems(
            self.read(self.entry)))
        if shutil.which("desktop-file-validate"):
            subprocess.run(["desktop-file-validate", self.entry], check=True)


# The files the AppArmor step reads under the sysroot (the launcher reads
# the same, tools/phi-browser.sh.in).
RESTRICT = "proc/sys/kernel/apparmor_restrict_unprivileged_userns"
ENABLED = "sys/module/apparmor/parameters/enabled"
# A sudo that logs its arguments and runs the command as the test's user
# (so the profile lands in the sysroot); FAKE_SUDO_FAIL makes it refuse.
FAKE_SUDO = """#!/bin/sh
echo "sudo $*" >>"$FAKE_SUDO_LOG"
[ -z "$FAKE_SUDO_FAIL" ] || { echo "sudo: a password is required" >&2; exit 1; }
exec "$@"
"""
FAKE_PARSER = """#!/bin/sh
echo "apparmor_parser $*" >>"$FAKE_SUDO_LOG"
[ -z "$FAKE_PARSER_FAIL" ] || { echo "apparmor_parser: cannot load" >&2; exit 1; }
"""


def profile_text(name):
    """The profile of one channel: /etc/apparmor.d/chrome of the build
    machine with the channel's name and the path under the channel's
    root."""
    return """\
# Phi Browser: written by install.sh's AppArmor step. Like
# /etc/apparmor.d/chrome, it allows everything; it gives the browser a name
# and the user namespaces its sandbox needs on a system that restricts them.

abi <abi/4.0>,
include <tunables/global>

profile {0} @{{HOME}}/.local/share/{0}/versions/*/chrome flags=(unconfined) {{
  userns,

  # Site-specific additions and overrides. See local/README for details.
  include if exists <local/{0}>
}}
""".format(name)


class AppArmorStepTest(InstallTestBase):
    # Linux-differs: the step: explain, ask once, sudo only on a yes, the
    # profile's form and path; the only sudo of the script; one root per
    # channel, so one profile per channel; the step is needed now; the
    # question is read from /dev/tty, never from the pipe. Choice: the
    # option names --apparmor-only and --no-apparmor, the texts, the exit
    # codes.
    name = "phi-browser"

    def setUp(self):
        super().setUp()
        self.sudo_log = os.path.join(self.tmp, "sudo.log")
        self.fake("sudo", FAKE_SUDO)
        self.fake("apparmor_parser", FAKE_PARSER)
        self.profile = os.path.join(self.sysroot, "etc/apparmor.d", self.name)
        self.tty = os.path.join(self.sysroot, "dev/tty")
        self.publish("0.1.0")

    def env(self, **extra):
        extra.setdefault("FAKE_SUDO_LOG", self.sudo_log)
        return super().env(**extra)

    def system(self, restrict="1", enabled="Y", newline=True):
        """The sysroot of a system with AppArmor's directory and these two
        values (None: no such file)."""
        os.makedirs(os.path.dirname(self.profile), exist_ok=True)
        for rel, value in ((RESTRICT, restrict), (ENABLED, enabled)):
            path = os.path.join(self.sysroot, rel)
            if value is None:
                if os.path.exists(path):
                    os.remove(path)
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w") as f:
                f.write(value + ("\n" if newline else ""))

    def answer(self, text):
        """A terminal (the sysroot's dev/tty) on which the user types
        |text|; the question is appended to it."""
        os.makedirs(os.path.dirname(self.tty), exist_ok=True)
        with open(self.tty, "w") as f:
            f.write(text)

    def typed(self):
        with open(self.tty) as f:
            return f.read()

    def sudo_calls(self):
        if not os.path.exists(self.sudo_log):
            return []
        with open(self.sudo_log) as f:
            return f.read().splitlines()

    def later(self):
        return "%s/install.sh --channel release --apparmor-only" % self.root

    def assert_profile_written(self):
        with open(self.profile) as f:
            self.assertEqual(profile_text(self.name), f.read())
        self.assertEqual(0o644, os.stat(self.profile).st_mode & 0o777)
        calls = self.sudo_calls()
        self.assertEqual(3, len(calls), calls)
        self.assertTrue(calls[0].startswith("sudo install -m 644 -- "),
                        calls)
        self.assertTrue(calls[0].endswith(" " + self.profile), calls)
        self.assertEqual(["sudo apparmor_parser -r " + self.profile,
                          "apparmor_parser -r " + self.profile], calls[1:])

    def assert_no_sudo(self):
        self.assertEqual([], self.sudo_calls())
        self.assertFalse(os.path.exists(self.profile))

    # When it asks.

    def test_a_yes_writes_and_loads_the_profile_after_the_install(self):
        self.system()
        self.answer("y\n")
        out = self.ok()
        self.assert_installed("0.1.0")
        self.assert_profile_written()
        # Why, on the standard output with the rest; the question itself on
        # the terminal it is answered on.
        self.assertIn("apparmor_restrict_unprivileged_userns", out.stdout)
        self.assertIn("/etc/apparmor.d/" + self.name, out.stdout)
        self.assertEqual("y\nWrite and load the profile now with sudo? [y/N] ",
                         self.typed())
        self.assertEqual([], [n for n in os.listdir(self.root)
                              if n.startswith(".") and n != ".lock"])

    def test_yes_in_any_case_counts(self):
        for text in ("Y\n", "yes\n", "YES\n"):
            with self.subTest(text=text):
                if os.path.exists(self.profile):
                    os.remove(self.profile)
                if os.path.exists(self.sudo_log):
                    os.remove(self.sudo_log)
                self.system()
                self.answer(text)
                self.ok()
                self.assert_profile_written()

    def test_any_other_answer_skips_it_and_says_how_to_do_it_later(self):
        for text in ("n\n", "\n", "", "sure\n"):
            with self.subTest(text=text):
                self.system()
                self.answer(text)
                out = self.ok()
                self.assert_installed("0.1.0")
                self.assert_no_sudo()
                self.assertIn(self.later(), out.stdout)

    def test_piped_the_answer_comes_from_the_terminal_not_the_pipe(self):
        self.system()
        self.answer("y\n")
        with open(SCRIPT) as f:
            text = f.read()
        out = self.run_script(stdin=text + "\n#n\n#n\n")
        self.assertEqual(0, out.returncode, out.stdout + out.stderr)
        self.assert_profile_written()

    def test_without_a_terminal_it_is_skipped_with_one_line(self):
        self.system()
        out = self.ok()
        self.assert_installed("0.1.0")
        self.assert_no_sudo()
        self.assertIn("no terminal", out.stdout)
        self.assertIn(self.later(), out.stdout)

    def test_values_without_a_line_end_count(self):
        # Linux-differs: a /proc/sys
        # file read in pieces ends without a line end.
        self.system(newline=False)
        self.answer("y\n")
        self.ok()
        self.assert_profile_written()

    def test_no_question_where_nothing_restricts(self):
        for restrict, enabled in (("0", "Y"), (None, "Y"), ("1", "N"),
                                  ("1", None)):
            with self.subTest(restrict=restrict, enabled=enabled):
                self.system(restrict, enabled)
                self.answer("y\n")
                out = self.ok()
                self.assertEqual("y\n", self.typed())
                self.assert_no_sudo()
                self.assertNotIn("AppArmor", out.stdout)

    def test_no_question_when_the_channels_profile_is_there(self):
        self.system()
        self.answer("y\n")
        os.makedirs(os.path.dirname(self.profile), exist_ok=True)
        with open(self.profile, "w") as f:
            f.write("mine\n")
        out = self.ok()
        self.assertEqual("y\n", self.typed())
        self.assertEqual([], self.sudo_calls())
        self.assertNotIn("AppArmor", out.stdout)

    def test_the_other_channels_profile_does_not_count(self):
        self.system()
        self.answer("y\n")
        other = os.path.join(self.sysroot, "etc/apparmor.d/phi-browser-canary")
        with open(other, "w") as f:
            f.write("mine\n")
        self.ok()
        self.assert_profile_written()

    def test_no_apparmor_never_asks(self):
        self.system()
        self.answer("y\n")
        out = self.ok(["--no-apparmor"])
        self.assert_installed("0.1.0")
        self.assertEqual("y\n", self.typed())
        self.assert_no_sudo()
        self.assertIn(self.later(), out.stdout)

    # When sudo or the parser fails.

    def test_a_refused_sudo_keeps_the_install_and_says_what_to_do(self):
        self.system()
        self.answer("y\n")
        out = self.ok(FAKE_SUDO_FAIL="1")
        self.assert_installed("0.1.0")
        self.assertFalse(os.path.exists(self.profile))
        self.assertIn(self.later(), out.stdout)
        self.assertEqual([], [n for n in os.listdir(self.root)
                              if n.startswith(".") and n != ".lock"])

    def test_a_failed_load_says_what_to_do(self):
        self.system()
        self.answer("y\n")
        out = self.ok(FAKE_PARSER_FAIL="1")
        self.assert_installed("0.1.0")
        self.assertIn(self.later(), out.stdout)

    # Only the step.

    def test_apparmor_only_downloads_nothing_and_does_not_ask(self):
        self.system()
        self.answer("n\n")
        out = self.ok(["--apparmor-only"])
        self.assertEqual([], self.server.requests)
        self.assertEqual("n\n", self.typed())
        self.assert_profile_written()
        self.assertFalse(os.path.exists(self.root))
        self.assertIn("/etc/apparmor.d/" + self.name, out.stdout)

    def test_apparmor_only_rewrites_a_profile_that_is_there(self):
        self.system()
        os.makedirs(os.path.dirname(self.profile), exist_ok=True)
        with open(self.profile, "w") as f:
            f.write("old\n")
        self.ok(["--apparmor-only"])
        self.assert_profile_written()

    def test_apparmor_only_where_nothing_restricts_changes_nothing(self):
        self.system("0")
        out = self.ok(["--apparmor-only"])
        self.assert_no_sudo()
        self.assertIn("not needed", out.stdout)

    def test_apparmor_only_fails_when_sudo_fails(self):
        self.system()
        out = self.fails(["--apparmor-only"], FAKE_SUDO_FAIL="1")
        self.assertFalse(os.path.exists(self.profile))
        self.assertIn("--apparmor-only", out.stderr)

    def test_apparmor_only_is_refused_as_root(self):
        self.fake("id", FAKE_ID)
        self.system()
        self.fails(["--apparmor-only"], FAKE_UID="0")
        self.assert_no_sudo()

    # Dry run and the options that do not go together.

    def test_dry_run_says_it_would_ask_and_does_nothing(self):
        self.system()
        self.answer("y\n")
        out = self.ok(["--dry-run"])
        self.assertEqual("y\n", self.typed())
        self.assert_no_sudo()
        self.assertIn("/etc/apparmor.d/" + self.name, out.stdout)
        self.assertIn("AppArmor", out.stdout)

    def test_dry_run_of_the_step_alone_says_what_it_would_do(self):
        self.system()
        out = self.ok(["--apparmor-only", "--dry-run"])
        self.assert_no_sudo()
        self.assertIn("apparmor_parser -r /etc/apparmor.d/" + self.name,
                      out.stdout)
        self.assertIn("Nothing was changed", out.stdout)

    def test_options_that_do_not_go_together(self):
        for args in (["--apparmor-only", "--uninstall"],
                     ["--no-apparmor", "--uninstall"],
                     ["--apparmor-only", "--no-apparmor"],
                     ["--apparmor-only", "--version", "0.1.0"],
                     ["--apparmor-only", "--no-desktop"]):
            with self.subTest(args=args):
                out = self.fails(args)
                self.assertIn("install.sh:", out.stderr)
                self.assert_no_sudo()
        self.assertEqual([], self.server.requests)

    # The result line when the profile is still missing at the end:
    # Linux-differs: a clear failure line; Choice: the wording.

    def assert_cannot_start_yet(self, out, result):
        self.assert_ends(out.stdout, result, "  " + self.later())
        self.assertNotIn("Start it with", out.stdout)
        self.assertNotIn("successfully", out.stdout)

    def test_a_yes_ends_with_success_after_the_step(self):
        self.system()
        self.answer("y\n")
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(out.stdout,
                         "Phi Browser 0.1.0 was installed successfully.",
                         "Start it with: phi-browser")
        self.assertIn("Wrote and loaded", out.stdout)

    def test_a_missing_profile_turns_the_result_line(self):
        cases = (("answered no", "n\n", [], {}),
                 ("--no-apparmor", "y\n", ["--no-apparmor"], {}),
                 ("no terminal", None, [], {}),
                 ("sudo refused", "y\n", [], {"FAKE_SUDO_FAIL": "1"}),
                 ("load failed", "y\n", [], {"FAKE_PARSER_FAIL": "1"}))
        for why, typed, args, extra in cases:
            with self.subTest(why=why):
                shutil.rmtree(self.sysroot)
                os.makedirs(self.sysroot)
                if os.path.exists(self.root):
                    shutil.rmtree(self.root)
                self.system()
                if typed is not None:
                    self.answer(typed)
                out = self.ok(args, PATH=self.with_bin(), **extra)
                self.assert_cannot_start_yet(
                    out, "Phi Browser 0.1.0 was installed, but it cannot "
                    "start until the AppArmor step is done:")
                self.assertEqual(1, out.stdout.count(self.later()),
                                 out.stdout)

    # Choice: the VM test line comes before the closing lines in this case
    # too.
    def test_a_vm_test_package_without_the_profile_says_so_too(self):
        self.publish("0.1.0", extra=vm_test_extra("0.1.0"))
        self.system()
        out = self.ok(["--no-apparmor"], PATH=self.with_bin())
        self.assert_ends(
            out.stdout, VM_TEST_LINE,
            "Phi Browser 0.1.0 was installed, but it cannot start until "
            "the AppArmor step is done:", "  " + self.later())

    def test_an_update_without_the_profile(self):
        self.system()
        self.ok(["--no-apparmor"])
        self.publish("0.2.0")
        out = self.ok(["--no-apparmor"], PATH=self.with_bin())
        self.assert_cannot_start_yet(
            out, "Phi Browser was updated from 0.1.0 to 0.2.0, but it "
            "cannot start until the AppArmor step is done:")

    def test_the_same_version_without_the_profile(self):
        self.system()
        self.ok(["--no-apparmor"])
        out = self.ok(["--no-apparmor"], PATH=self.with_bin())
        self.assert_cannot_start_yet(
            out, "Phi Browser 0.1.0 was already installed, but it cannot "
            "start until the AppArmor step is done:")

    def test_help_names_the_two_options(self):
        out = self.ok(["--help"])
        self.assertIn("--apparmor-only", out.stdout)
        self.assertIn("--no-apparmor", out.stdout)

    # Choice (one rule in two files, kept equal by this test):
    # the launcher and the script see the same restriction
    # (the AppArmor half of the launcher's rule; the setuid helper half is
    # not the script's: the package ships no chrome-sandbox, and one
    # cannot be made setuid without root).
    def test_the_script_offers_the_step_exactly_where_the_launcher_refuses(
            self):
        launcher = os.path.join(self.tmp, "launcher")
        os.makedirs(os.path.join(launcher, "current"))
        shutil.copy(SLEEP, os.path.join(launcher, "current", "chrome"))
        make_package.write_launcher(launcher, "release")
        for restrict in (None, "0", "1"):
            for enabled in (None, "N", "Y"):
                for has_profile in (False, True):
                    for newline in (False, True):
                        case = dict(restrict=restrict, enabled=enabled,
                                    has_profile=has_profile, newline=newline)
                        with self.subTest(**case):
                            self.check_same_rule(launcher, **case)

    def check_same_rule(self, launcher, restrict, enabled, has_profile,
                        newline):
        shutil.rmtree(self.sysroot)
        os.makedirs(self.sysroot)
        self.system(restrict, enabled, newline)
        if has_profile:
            os.makedirs(os.path.dirname(self.profile), exist_ok=True)
            with open(self.profile, "w") as f:
                f.write("mine\n")
        refused = subprocess.run(
            ["sh", os.path.join(launcher, "phi-browser"), "0"],
            env=self.env(), capture_output=True, text=True,
            timeout=30).returncode != 0
        out = self.ok(["--dry-run"])
        self.assertEqual(refused, "AppArmor" in out.stdout, out.stdout)


class CanaryAppArmorProfileTest(InstallTestBase):
    # Linux-differs: canary installs into its own root, so its profile is
    # its own; the uninstall hint names it.
    def test_canary_uninstall_names_the_canary_profile(self):
        root = os.path.join(self.home, ".local/share/phi-browser-canary")
        os.makedirs(os.path.join(root, "versions"))
        profile = os.path.join(self.sysroot,
                               "etc/apparmor.d/phi-browser-canary")
        os.makedirs(os.path.dirname(profile))
        with open(profile, "w") as f:
            f.write("mine\n")
        out = self.ok(["--uninstall", "--channel", "canary"])
        self.assertIn(
            "sudo apparmor_parser -R /etc/apparmor.d/phi-browser-canary",
            out.stdout)
        self.assertIn("sudo rm /etc/apparmor.d/phi-browser-canary",
                      out.stdout)
        self.assertNotIn("the same profile", out.stdout)


VM_TEST_LINE = "This is a VM test build, not a release."


def vm_test_extra(version):
    """The marker of a VM test package (make_package.py --vm-test)."""
    return {version + "/VM_TEST": b"This is a VM test build, not a release.\n"}


class ResultLineTest(InstallTestBase):
    # Linux-differs: a clear success or failure line at the end; Choice:
    # the wording.
    # Choice: one line before the two closing lines when the installed
    # package carries VM_TEST, so the last two stay as they were.
    def test_a_vm_test_package_says_so_before_the_two_closing_lines(self):
        self.publish("0.1.0", extra=vm_test_extra("0.1.0"))
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(out.stdout, VM_TEST_LINE,
                         "Phi Browser 0.1.0 was installed successfully.",
                         "Start it with: phi-browser")
        self.assertEqual(1, out.stdout.count(VM_TEST_LINE))

    # Choice: same item (a package without the marker: no such line).
    def test_a_release_package_says_nothing_of_a_vm_test(self):
        self.publish("0.1.0")
        out = self.ok(PATH=self.with_bin())
        self.assertNotIn("VM test", out.stdout)

    # Linux-differs: a VM test package of the installed version is another
    # package, so it is fetched; the line follows what is installed.
    def test_a_vm_test_package_of_the_installed_version_is_fetched(self):
        self.install("0.1.0")
        self.publish("0.1.0", extra=vm_test_extra("0.1.0"))
        out = self.ok(["--version", "0.1.0"], PATH=self.with_bin())
        self.assert_ends(
            out.stdout, VM_TEST_LINE,
            "Phi Browser 0.1.0 was replaced by another package of it "
            "successfully.",
            "Start it with: phi-browser")
        self.assertTrue(os.path.exists(os.path.join(
            self.root, "versions/0.1.0/VM_TEST")))

    def test_a_first_install_ends_with_success_and_the_start_hint(self):
        self.publish("0.1.0")
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(out.stdout,
                         "Phi Browser 0.1.0 was installed successfully.",
                         "Start it with: phi-browser")

    def test_the_path_form_of_the_start_hint_comes_last(self):
        self.publish("0.1.0")
        out = self.ok()
        self.assert_ends(
            out.stdout, "Phi Browser 0.1.0 was installed successfully.",
            "%s is not in your PATH; add it, e.g. in ~/.profile:" %
            os.path.dirname(self.link),
            '  export PATH="$HOME/.local/bin:$PATH"',
            "or start it with: " + self.link)

    def test_an_update_names_both_versions(self):
        self.install("0.1.0")
        out = self.install("0.2.0", PATH=self.with_bin())
        self.assert_ends(
            out.stdout,
            "Phi Browser was updated from 0.1.0 to 0.2.0 successfully.",
            "Start it with: phi-browser")

    def test_a_downgrade_says_back_to(self):
        self.install("0.2.0")
        self.publish("0.1.0", latest=False)
        out = self.ok(["--version", "0.1.0"], PATH=self.with_bin())
        self.assert_ends(
            out.stdout,
            "Phi Browser was changed from 0.2.0 back to 0.1.0 successfully.",
            "Start it with: phi-browser")

    def test_the_same_version_says_nothing_to_update(self):
        self.install("0.1.0")
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(
            out.stdout,
            "Phi Browser 0.1.0 was already installed; nothing to update.",
            "Start it with: phi-browser")

    def test_update_through_the_launcher_ends_the_same_way(self):
        self.install("0.1.0")
        self.publish("0.2.0")
        out = subprocess.run([self.link, "update"],
                             env=self.env(PATH=self.with_bin()),
                             capture_output=True, text=True, timeout=120,
                             cwd=self.tmp)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_ends(
            out.stdout,
            "Phi Browser was updated from 0.1.0 to 0.2.0 successfully.",
            "Start it with: phi-browser")

    def last_error(self, out):
        return out.stderr.rstrip("\n").split("\n")[-1]

    def publish_damaged(self, version):
        """|version| with one byte changed and the checksum of the real
        bytes."""
        body = tarball(version)
        self.publish(version, body=body[:-1] + bytes([body[-1] ^ 1]),
                     sha="%s  %s\n" % (hashlib.sha256(body).hexdigest(),
                                       tarball_name(version)))

    def test_a_damaged_version_fetched_again_says_reinstalled(self):
        self.install("0.1.0")
        os.remove(os.path.join(self.root, "versions/0.1.0/chrome"))
        out = self.ok(PATH=self.with_bin())
        self.assert_ends(out.stdout,
                         "Phi Browser 0.1.0 was reinstalled successfully.",
                         "Start it with: phi-browser")

    def test_a_failed_update_without_a_usable_old_version(self):
        self.install("0.1.0")
        os.remove(os.path.join(self.root, "versions/0.1.0/chrome"))
        self.publish_damaged("0.2.0")
        out = self.fails()
        self.assertEqual(
            "Update failed: %s does not match its checksum (the download "
            "is damaged or incomplete); nothing was changed" %
            tarball_name("0.2.0"), self.last_error(out))

    def test_a_failure_after_the_switch_names_the_new_version(self):
        self.install("0.1.0")
        bindir = os.path.dirname(self.link)
        shutil.rmtree(bindir)
        with open(bindir, "w") as f:
            f.write("not a directory\n")
        self.publish("0.2.0")
        out = self.fails()
        self.assertEqual(
            "Update failed: cannot link %s; Phi Browser 0.2.0 is in place; "
            "run the update again to finish it." % self.link,
            self.last_error(out))
        self.assertEqual("versions/0.2.0", self.current())
        self.assertNotIn("successfully", out.stdout)

    def test_a_failed_first_download_says_installation_failed(self):
        self.server.files[self.server.prefix +
                          "/releases/latest/download/VERSION"] = b"0.1.0\n"
        out = self.fails()
        self.assertEqual(
            "Installation failed: cannot download %s/releases/download/"
            "v0.1.0/%s" % (self.server.base, tarball_name("0.1.0")),
            self.last_error(out))
        self.assertNotIn("successfully", out.stdout)

    def test_a_checksum_mismatch_of_a_first_install(self):
        self.publish_damaged("0.1.0")
        out = self.fails()
        self.assertEqual(
            "Installation failed: %s does not match its checksum (the "
            "download is damaged or incomplete); nothing was changed" %
            tarball_name("0.1.0"), self.last_error(out))

    def test_a_failed_update_names_the_version_still_installed(self):
        self.install("0.1.0")
        self.publish_damaged("0.2.0")
        out = self.fails()
        self.assertEqual(
            "Update failed: %s does not match its checksum (the download "
            "is damaged or incomplete); nothing was changed; Phi Browser "
            "0.1.0 is still installed and can be used." %
            tarball_name("0.2.0"), self.last_error(out))
        self.assert_installed("0.1.0")

    def test_a_failed_update_download(self):
        self.install("0.1.0")
        self.server.files[self.server.prefix +
                          "/releases/latest/download/VERSION"] = b"0.2.0\n"
        out = self.fails()
        self.assertEqual(
            "Update failed: cannot download %s/releases/download/v0.2.0/%s; "
            "Phi Browser 0.1.0 is still installed and can be used." %
            (self.server.base, tarball_name("0.2.0")), self.last_error(out))

    def test_option_errors_keep_their_prefix(self):
        out = self.fails(["--bogus"])
        self.assertTrue(self.last_error(out).startswith("install.sh: "),
                        out.stderr)

    def test_a_dry_run_failure_keeps_its_prefix(self):
        out = self.fails(["--dry-run"])
        self.assertTrue(self.last_error(out).startswith("install.sh: "),
                        out.stderr)


# A curl or wget that logs its arguments (one run per line) and runs the
# real one; FAKE_WGET_OLD makes wget's --help lack --show-progress.
FAKE_FETCHER = """#!/bin/sh
if [ "$1" = --help ] && [ -n "$FAKE_WGET_OLD" ]; then
  echo "GNU Wget 1.15, a non-interactive network retriever."
  echo "  -q,  --quiet                     quiet (no output)."
  exit 0
fi
[ "$1" = --help ] || echo "$*" >>"$FAKE_FETCH_LOG"
exec %s "$@"
"""


class ProgressTest(InstallTestBase):
    # Linux-differs: the download shows its progress; Choice: the fetcher's
    # own progress, the tarball only, only on a terminal.
    def setUp(self):
        super().setUp()
        self.fetch_log = os.path.join(self.tmp, "fetch.log")
        self.publish("0.1.0")

    def env(self, **extra):
        extra.setdefault("FAKE_FETCH_LOG", self.fetch_log)
        return super().env(**extra)

    def use(self, tool):
        real = shutil.which(tool)
        if not real:
            self.skipTest("no %s on this machine" % tool)
        self.fake(tool, FAKE_FETCHER % real)
        if tool == "wget":
            return self.fakebin + ":" + self.tools_path(["curl"])
        return None

    def on_terminal(self, **extra):
        """Runs the script with standard error on a pseudo-terminal."""
        master, slave = pty.openpty()
        p = subprocess.Popen(["bash", SCRIPT], env=self.env(**extra),
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=slave, cwd=self.tmp, text=True,
                             start_new_session=True)
        self.procs.append(p)
        os.close(slave)
        seen = []

        def drain():
            while True:
                try:
                    data = os.read(master, 4096)
                except OSError:
                    break
                if not data:
                    break
                seen.append(data)

        t = threading.Thread(target=drain)
        t.start()
        p.communicate(timeout=120)
        t.join(WAIT_LIMIT)
        os.close(master)
        self.assertEqual(0, p.returncode, b"".join(seen))
        self.assert_installed("0.1.0")

    def runs(self):
        """{what was fetched: its arguments without the URL}."""
        with open(self.fetch_log) as f:
            lines = f.read().splitlines()
        result = {}
        for line in lines:
            args = line.split()
            url = args[-1]
            what = ("sha256" if url.endswith(".sha256") else
                    "tarball" if url.endswith(".tar.gz") else "version")
            result[what] = args[:-1]
        self.assertEqual({"version", "tarball", "sha256"}, set(result))
        return result

    def test_curl_shows_the_tarballs_progress_on_a_terminal(self):
        self.use("curl")
        self.on_terminal()
        runs = self.runs()
        tar = runs["tarball"]
        self.assertIn("--progress-bar", tar)
        flags = "".join(a[1:] for a in tar
                        if a.startswith("-") and not a.startswith("--"))
        self.assertNotIn("s", flags, tar)
        for flag in "fSL":
            self.assertIn(flag, flags, tar)
        for what in ("version", "sha256"):
            self.assertNotIn("--progress-bar", runs[what])
            self.assertIn("-fsSL", runs[what])

    def test_curl_is_silent_without_a_terminal(self):
        self.use("curl")
        self.ok()
        for args in self.runs().values():
            self.assertNotIn("--progress-bar", args)
            self.assertIn("-fsSL", args)

    def test_wget_shows_the_tarballs_progress_on_a_terminal(self):
        path = self.use("wget")
        self.on_terminal(PATH=path)
        runs = self.runs()
        self.assertIn("--show-progress", runs["tarball"])
        self.assertIn("-q", runs["tarball"])
        for what in ("version", "sha256"):
            self.assertNotIn("--show-progress", runs[what])
            self.assertIn("-q", runs[what])

    def test_an_old_wget_without_the_option_stays_quiet(self):
        path = self.use("wget")
        self.on_terminal(PATH=path, FAKE_WGET_OLD="1")
        for args in self.runs().values():
            self.assertNotIn("--show-progress", args)
            self.assertIn("-q", args)

    def test_wget_is_silent_without_a_terminal(self):
        path = self.use("wget")
        self.ok(PATH=path)
        for args in self.runs().values():
            self.assertNotIn("--show-progress", args)


def package_script(version):
    """tools/install.sh as a later package would carry it: the same script,
    and on every run it says on stderr which package it came from."""
    with open(SCRIPT) as f:
        text = f.read()
    hook = "phi_init() {\n"
    if text.count(hook) != 1:
        raise AssertionError("install.sh has no single %r" % hook)
    return text.replace(hook, hook + "  echo 'install.sh of the %s package'"
                        " >&2\n" % version)


class PackageScriptTest(InstallTestBase):
    # Linux-differs: the package carries install.sh, checked with the
    # package's checksum; after the install the installed copy is the
    # package's; the script and the package are of one version, so a
    # downgrade too; Choice: a package without one, or one that does not
    # parse: the running script's own text, as before, and nothing is
    # printed about it.
    """Which text $root/install.sh gets: the package's install.sh when it has
    one that bash -n accepts, otherwise the running script's own."""

    def installed(self):
        with open(os.path.join(self.root, "install.sh")) as f:
            return f.read()

    def install_once_for_own_text(self):
        """What the running script writes as its installed copy: the text an
        install of a package without install.sh leaves."""
        self.install("0.0.9")
        text = self.installed()
        shutil.rmtree(os.path.join(self.home, ".local"))
        return text

    def test_an_update_installs_the_packages_script(self):
        own = self.install_once_for_own_text()
        self.install("0.1.0")
        self.assertEqual(own, self.installed())
        script = package_script("0.2.0")
        self.publish("0.2.0", install_sh=script)
        out = self.ok()
        self.assert_installed("0.2.0")
        self.assertEqual(script, self.installed())
        # The running script finished the install: the package's script did
        # not run.
        self.assertNotIn("install.sh of the 0.2.0 package", out.stderr)

    def test_a_package_without_one_keeps_the_running_scripts_text(self):
        own = self.install_once_for_own_text()
        self.publish("0.1.0", install_sh=package_script("0.1.0"))
        self.ok()
        self.publish("0.2.0")
        self.ok()
        self.assert_installed("0.2.0")
        self.assertEqual(own, self.installed())

    def test_a_script_that_does_not_parse_is_not_installed(self):
        own = self.install_once_for_own_text()
        self.publish("0.1.0", install_sh="#!/bin/bash\n{\nphi_init() {\n")
        out = self.ok()
        self.assert_installed("0.1.0")
        self.assertEqual(own, self.installed())
        # Nothing is said about it.
        self.assertNotIn("install.sh", out.stdout + out.stderr)
        self.assertNotIn("syntax", out.stdout + out.stderr)

    def test_a_repair_run_installs_the_packages_script_too(self):
        script = package_script("0.1.0")
        self.publish("0.1.0", install_sh=script)
        self.ok()
        os.remove(os.path.join(self.root, "install.sh"))
        out = self.ok()
        self.assertIn("repairing", out.stdout)
        self.assertEqual(script, self.installed())

    def test_a_downgrade_installs_the_older_packages_script(self):
        self.publish("0.2.0", install_sh=package_script("0.2.0"))
        self.ok()
        older = package_script("0.1.0")
        self.publish("0.1.0", latest=False, install_sh=older)
        self.ok(["--version", "0.1.0"])
        self.assert_installed("0.1.0")
        self.assertEqual(older, self.installed())

    def test_phi_browser_update_then_runs_the_new_copy(self):
        self.install("0.1.0")
        self.publish("0.2.0", install_sh=package_script("0.2.0"))
        first = subprocess.run([self.link, "update"], env=self.env(),
                               capture_output=True, text=True, timeout=120,
                               cwd=self.tmp)
        self.assertEqual(0, first.returncode, first.stderr)
        self.assert_installed("0.2.0")
        self.assertNotIn("install.sh of the 0.2.0 package", first.stderr)
        self.publish("0.3.0")
        second = subprocess.run([self.link, "update"], env=self.env(),
                                capture_output=True, text=True, timeout=120,
                                cwd=self.tmp)
        self.assertEqual(0, second.returncode, second.stderr)
        self.assert_installed("0.3.0")
        self.assertIn("install.sh of the 0.2.0 package", second.stderr)


class ThroughTheLauncherTest(InstallTestBase):
    # Linux-differs: phi-browser update / uninstall run the installed
    # install.sh.
    """update and uninstall as the user types them: the installed launcher
    (a copy of the package's, tools/phi-browser.sh.in) runs the installed
    install.sh."""

    def test_update_installs_the_newest_version(self):
        self.install("0.1.0")
        self.publish("0.2.0")
        out = subprocess.run([self.link, "update"], env=self.env(),
                             capture_output=True, text=True, timeout=120,
                             cwd=self.tmp)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_installed("0.2.0")

    def test_update_passes_the_users_arguments(self):
        self.install("0.2.0")
        self.publish("0.1.0", latest=False)
        out = subprocess.run([self.link, "update", "--version", "0.1.0"],
                             env=self.env(), capture_output=True, text=True,
                             timeout=120, cwd=self.tmp)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assert_installed("0.1.0")

    def test_uninstall_removes_it(self):
        self.install("0.1.0")
        out = subprocess.run([self.link, "uninstall"], env=self.env(),
                             capture_output=True, text=True, timeout=120,
                             cwd=self.tmp)
        self.assertEqual(0, out.returncode, out.stderr)
        self.assertFalse(os.path.lexists(self.root))
        self.assertFalse(os.path.lexists(self.link))

    def test_an_error_is_passed_on(self):
        self.install("0.1.0")
        out = subprocess.run([self.link, "update", "--bogus"], env=self.env(),
                             capture_output=True, text=True, timeout=120,
                             cwd=self.tmp)
        self.assertNotEqual(0, out.returncode)
        self.assertIn("unknown option", out.stderr)


if __name__ == "__main__":
    unittest.main()
