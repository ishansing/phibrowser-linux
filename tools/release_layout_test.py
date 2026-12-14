#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of tools/release_layout.py: it lays out what a release publishes (the
public repository's install.sh and the five attachments of a release) from
tarballs made by tools/make_package.py --tarball, and refuses anything
tools/install.sh would not accept. The tarballs here are fakes built by
tools/install_test.py; the last tests serve the layout from 127.0.0.1 under
GitHub's paths and run the real tools/install.sh against it. Every proxy
variable points at a closed local port, so nothing reaches a host outside the
machine. Run: python3 tools/release_layout_test.py

Where the expectations come from: the names, the .sha256 form and the tag are
what tools/install.sh fetches (its phi_install and phi_download); the rest are
choices: hosting on GitHub, the release channel only, a SHA-256 file and no
signature."""

import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(TOOLS_DIR, "release_layout.py")
INSTALL_SH = os.path.join(TOOLS_DIR, "install.sh")
LAUNCHER_TEMPLATE = os.path.join(TOOLS_DIR, "phi-browser.sh.in")
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import desktop_entry  # noqa: E402
import install_test  # noqa: E402
import make_package  # noqa: E402

ARCHES = ("x86_64", "aarch64")
MACHINES = {"x86_64": 0x3e, "aarch64": 0xb7}


def chrome_for(arch, tmp):
    """A runnable ELF whose e_machine word says |arch| (a patched copy of
    sleep: only its header is read here, and only its x86_64 form is run)."""
    with open(install_test.SLEEP, "rb") as f:
        data = bytearray(f.read())
    data[18:20] = MACHINES[arch].to_bytes(2, "little")
    path = os.path.join(tmp, "chrome-" + arch)
    with open(path, "wb") as f:
        f.write(data)
    os.chmod(path, 0o755)
    return path


class LayoutBase(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="release_layout_test.")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.src = os.path.join(self.tmp, "src")
        os.makedirs(self.src)
        self.out = os.path.join(self.tmp, "out")
        self.chromes = {a: chrome_for(a, self.tmp) for a in ARCHES}

    def make(self, version="0.1.0", arch="x86_64", name=None, sha="ok",
             subdir=None, body=None, channel="release", **kw):
        """Writes a fake tarball and its .sha256 into src[/subdir]; sha is
        "ok", None (no file) or the text of the file."""
        kw.setdefault("chrome", self.chromes[arch])
        data = body if body is not None else install_test.tarball(
            version, arch=arch, channel=channel, **kw)
        name = name or install_test.tarball_name(version, arch)
        where = os.path.join(self.src, subdir or "")
        os.makedirs(where, exist_ok=True)
        with open(os.path.join(where, name), "wb") as f:
            f.write(data)
        if sha == "ok":
            sha = "%s  %s\n" % (hashlib.sha256(data).hexdigest(), name)
        if sha is not None:
            with open(os.path.join(where, name + ".sha256"), "w") as f:
                f.write(sha)
        return where

    def make_both(self, version="0.1.0", **kw):
        for arch in ARCHES:
            self.make(version, arch, **kw)

    def run_tool(self, *extra, dirs=None, out=None):
        cmd = [sys.executable, "-I", SCRIPT, "--out", out or self.out]
        cmd += list(extra) + (dirs if dirs is not None else [self.src])
        return subprocess.run(cmd, capture_output=True, text=True,
                              timeout=120, cwd=self.tmp)

    def ok(self, *extra, **kw):
        res = self.run_tool(*extra, **kw)
        self.assertEqual(0, res.returncode, res.stdout + res.stderr)
        return res

    def refused(self, *extra, **kw):
        """The tool fails with a message and writes nothing."""
        res = self.run_tool(*extra, **kw)
        self.assertNotEqual(0, res.returncode, res.stdout + res.stderr)
        # A message of the tool, not a traceback.
        self.assertTrue(res.stderr.startswith("release_layout: "),
                        res.stderr)
        self.assertNotIn("Traceback", res.stderr)
        self.assertFalse(os.path.exists(kw.get("out") or self.out),
                         "the output directory was written")
        return res

    def tree(self):
        result = {}
        for dirpath, dirnames, filenames in os.walk(self.out):
            for name in dirnames + filenames:
                path = os.path.join(dirpath, name)
                rel = os.path.relpath(path, self.out)
                if os.path.isdir(path):
                    result[rel] = "dir"
                else:
                    result[rel] = "%o" % (os.stat(path).st_mode & 0o777)
        return result


def names(version="0.1.0"):
    return sorted(
        ["VERSION"] + [install_test.tarball_name(version, a) for a in ARCHES] +
        [install_test.tarball_name(version, a) + ".sha256" for a in ARCHES])


def read(path, mode="rb"):
    with open(path, mode) as f:
        return f.read()


class LayoutTest(LayoutBase):
    def setUp(self):
        super().setUp()
        self.make_both()
        self.ok()
        self.release = os.path.join(self.out, "release-v0.1.0")

    def test_the_tree_and_the_modes(self):
        tree = self.tree()
        want = {"repo": "dir", "repo/install.sh": "755",
                "release-v0.1.0": "dir", "PUBLISH.txt": None}
        for name in names():
            want["release-v0.1.0/" + name] = None
        self.assertEqual(sorted(want), sorted(tree))
        for rel, mode in want.items():
            if mode:
                self.assertEqual(mode, tree[rel], rel)

    def test_version_is_one_line(self):
        self.assertEqual(b"0.1.0\n", read(os.path.join(self.release,
                                                       "VERSION")))

    def test_install_sh_is_the_checkouts_byte_for_byte(self):
        self.assertEqual(read(INSTALL_SH), read(os.path.join(
            self.out, "repo", "install.sh")))

    def test_tarballs_and_checksums_are_copied_unchanged(self):
        for arch in ARCHES:
            name = install_test.tarball_name("0.1.0", arch)
            for suffix in ("", ".sha256"):
                self.assertEqual(
                    read(os.path.join(self.src, name + suffix)),
                    read(os.path.join(self.release, name + suffix)))

    def test_publish_txt_names_the_five_files_and_the_tag(self):
        text = read(os.path.join(self.out, "PUBLISH.txt"), "r")
        self.assertIn("v0.1.0", text)
        self.assertEqual(1, text.count("gh release create"))
        self.assertIn("install.sh", text)
        # Every attachment path in the text, and nothing else of the form.
        found = sorted(set(re.findall(
            r"release-v0\.1\.0/([A-Za-z0-9._-]+)", text)))
        self.assertEqual(names(), found)
        self.assertNotIn("canary", text)
        # The gh line is text: the tool did not run it (no gh, no git).
        self.assertIn("--latest", text)

    def test_it_says_where_it_wrote(self):
        res = self.run_tool(out=os.path.join(self.tmp, "again"))
        self.assertIn(os.path.join(self.tmp, "again"), res.stdout)


class RefusalTest(LayoutBase):
    def test_name_not_of_the_form(self):
        self.make("0.1.0", "x86_64", name="phi-browser-0.1-x86_64.tar.gz")
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("phi-browser-0.1-x86_64.tar.gz", res.stderr)

    def test_name_with_unknown_architecture(self):
        self.make_both()
        self.make("0.1.0", "x86_64",
                  name="phi-browser-0.1.0-riscv64.tar.gz")
        self.refused()

    def test_missing_sha256_file(self):
        self.make("0.1.0", "x86_64", sha=None)
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn(".sha256", res.stderr)

    def test_sha256_that_does_not_match(self):
        self.make("0.1.0", "x86_64", sha="%s  %s\n" % (
            "0" * 64, install_test.tarball_name("0.1.0", "x86_64")))
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("match", res.stderr)

    def test_sha256_of_the_wrong_form(self):
        name = install_test.tarball_name("0.1.0", "x86_64")
        data = install_test.tarball("0.1.0", chrome=self.chromes["x86_64"])
        good = hashlib.sha256(data).hexdigest()
        for text in ("%s  %s\n%s  %s\n" % (good, name, good, name),
                     "%s  %s\n" % (good.upper(), name),
                     "%s  other.tar.gz\n" % good,
                     "%s %s\n" % (good, name),
                     "%s\n" % good, ""):
            with self.subTest(text=text):
                shutil.rmtree(self.src, True)
                os.makedirs(self.src)
                self.make("0.1.0", "x86_64", sha=text, body=data)
                self.make("0.1.0", "aarch64")
                self.refused()

    def test_two_top_level_directories(self):
        self.make("0.1.0", "x86_64", extra={"other/file": b"x"})
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_top_level_directory_is_not_the_version(self):
        self.make("0.1.0", "x86_64", top="0.1.1")
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_version_file_differs_from_the_name(self):
        self.make("0.1.0", "x86_64", version_text="0.1.1")
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("VERSION", res.stderr)

    def test_canary_tarball_is_refused(self):
        self.make("0.1.0", "x86_64", channel="canary")
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("canary", res.stderr)

    def test_missing_channel_file(self):
        self.make("0.1.0", "x86_64", drop=("CHANNEL",))
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_chrome_of_the_other_architecture(self):
        self.make("0.1.0", "x86_64", chrome=self.chromes["aarch64"])
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("aarch64", res.stderr)

    def test_chrome_is_not_an_elf(self):
        text = os.path.join(self.tmp, "not-elf")
        with open(text, "w") as f:
            f.write("#!/bin/sh\n")
        self.make("0.1.0", "x86_64", chrome=text)
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_no_chrome_in_the_tarball(self):
        self.make("0.1.0", "x86_64", drop=("chrome",))
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_not_a_gzip_tarball(self):
        self.make("0.1.0", "x86_64", body=b"not a tarball")
        self.make("0.1.0", "aarch64")
        self.refused()

    def test_versions_differ(self):
        self.make("0.1.0", "x86_64")
        self.make("0.1.1", "aarch64")
        res = self.refused()
        self.assertIn("0.1.1", res.stderr)

    def test_one_architecture_missing(self):
        self.make("0.1.0", "x86_64")
        res = self.refused()
        self.assertIn("aarch64", res.stderr)

    def test_the_same_architecture_twice(self):
        self.make_both()
        self.make("0.1.0", "x86_64", subdir="again")
        self.refused(dirs=[self.src, os.path.join(self.src, "again")])

    def test_no_tarball_at_all(self):
        self.refused()

    def test_output_directory_that_is_not_empty(self):
        self.make_both()
        os.makedirs(self.out)
        with open(os.path.join(self.out, "keep"), "w") as f:
            f.write("mine\n")
        res = self.run_tool()
        self.assertNotEqual(0, res.returncode)
        self.assertNotEqual("", res.stderr.strip())
        self.assertEqual(["keep"], os.listdir(self.out))

    def test_empty_output_directory_is_fine(self):
        self.make_both()
        os.makedirs(self.out)
        self.ok()
        self.assertIn("PUBLISH.txt", os.listdir(self.out))

    def test_output_is_a_file(self):
        self.make_both()
        with open(self.out, "w") as f:
            f.write("a file\n")
        res = self.run_tool()
        self.assertNotEqual(0, res.returncode)
        self.assertEqual("a file\n", read(self.out, "r"))


class OneArchitectureTest(LayoutBase):
    def test_named_architecture_alone_is_allowed(self):
        self.make("0.1.0", "x86_64")
        self.ok("--only-arch", "x86_64")
        want = sorted(["VERSION", install_test.tarball_name("0.1.0"),
                       install_test.tarball_name("0.1.0") + ".sha256"])
        self.assertEqual(want, sorted(os.listdir(
            os.path.join(self.out, "release-v0.1.0"))))
        text = read(os.path.join(self.out, "PUBLISH.txt"), "r")
        self.assertNotIn("aarch64", text)

    def test_named_architecture_must_be_there(self):
        self.make("0.1.0", "aarch64")
        res = self.refused("--only-arch", "x86_64")
        self.assertIn("x86_64", res.stderr)

    def test_other_architecture_is_not_taken_along(self):
        self.make_both()
        self.refused("--only-arch", "x86_64")


class ReadsSeveralDirectoriesTest(LayoutBase):
    def test_the_tarballs_may_lie_in_one_directory_each(self):
        self.make("0.1.0", "x86_64", subdir="a")
        self.make("0.1.0", "aarch64", subdir="b")
        self.ok(dirs=[os.path.join(self.src, "a"),
                      os.path.join(self.src, "b")])
        self.assertEqual(names(), sorted(os.listdir(
            os.path.join(self.out, "release-v0.1.0"))))


# The patterns of internal references. A file that is published (install.sh
# goes into the public repository, the launcher into every package) says
# what its code does and cites Chromium's files; it does not name the
# workspace's tickets, decisions, notes, people's answers or paths, nor the
# Mac and Windows clients' repositories.
INTERNAL = [
    (r"\bC\d{3}\b", "decision number (C000)"),
    (r"\bQ\d{2,3}\b", "question number"),
    (r"\bKI-?\d+\b", "known-issue number"),
    (r"\b[IM]\d(-\d+)?\b", "ticket id (I0, M9-99)"),
    (r"\bPS\d\b", "ticket id (PS0)"),
    (r"(?i)\btickets?\b", "the word ticket"),
    (r"(?i)\bdecisions?\b", "the word decision"),
    (r"(?i)\bsurvey", "survey"),
    (r"(?i)\borchestrator", "the orchestrator"),
    (r"(?i)\bnotes/", "notes/ path"),
    (r"(?i)-report\b|\breports?/", "report file"),
    (r"/[\w.-]*workspace\b|/home/", "workspace or home path"),
    (r"\b20\d\d-\d\d-\d\d\b", "date"),
    (r"phibrowser-(mac|win)", "Mac or Windows client repository"),
    (r"\.nsi\b|\.xcconfig\b|Info\.plist", "file of the Mac or Windows client"),
    (r"(?i)\bSURVEY-|\.md\b", "workspace document"),
    (r"\btools/|make_package", "path of an unpublished source file"),
    (r"\bWindows\b", "reference to another platform's installer"),
]


def internal_references(text):
    found = []
    for number, line in enumerate(text.split("\n"), 1):
        for pattern, what in INTERNAL:
            if re.search(pattern, line):
                found.append("%d: %s: %s" % (number, what, line.strip()))
                break
    return found


class PublishedTextTest(LayoutBase):
    def test_install_sh_of_the_layout_has_no_internal_reference(self):
        self.make_both()
        self.ok()
        text = read(os.path.join(self.out, "repo", "install.sh"), "r")
        self.assertEqual([], internal_references(text))

    def test_generated_launchers_have_no_internal_reference(self):
        for channel in ("release", "canary"):
            with self.subTest(channel=channel):
                self.assertEqual(
                    [], internal_references(
                        make_package.launcher_text(channel)))

    def test_desktop_entries_and_icon_names_have_no_internal_reference(self):
        for channel in ("release", "canary"):
            with self.subTest(channel=channel):
                self.assertEqual([], internal_references(
                    desktop_entry.entry_text(channel)))
                self.assertEqual([], internal_references("\n".join(
                    rel for _, rel in desktop_entry.icons(channel))))

    def test_the_guard_sees_what_it_is_meant_to_see(self):
        for text in ("# decision C000", "# ticket I0", "# survey Z9",
                     "# the orchestrator's answer", "# notes/a/b",
                     "# of 2001-02-03", "# /srv/dev_workspace/x",
                     "# phibrowser-win installer", "# SURVEY-X.md",
                     "# M9-99", "# KI-99999", "# see tools/make_package.py",
                     "# as a Windows uninstaller does"):
            self.assertNotEqual([], internal_references(text), text)
        for text in ("# chrome/common/chrome_paths_linux.cc:129-141",
                     "# the user's own directory",
                     "# content/browser/zygote_host/zygote_host_impl_linux"
                     ".cc:102-157"):
            self.assertEqual([], internal_references(text), text)


# The release build's argument templates, in the optional directory .claude/
# when it is present.
RELEASE_ARGS_DIR = os.path.join(os.path.dirname(TOOLS_DIR), ".claude",
                                "tools", "release-args")


@unittest.skipUnless(os.path.isdir(RELEASE_ARGS_DIR),
                     "no release build templates (.claude/ is not in this "
                     "checkout)")
class ReleaseArgsTemplateTest(unittest.TestCase):
    """The release build's argument templates (.claude/tools/release-args/)
    carry no secret value: the release build joins those in with one
    import() of a file that holds them."""

    def templates(self):
        names = sorted(n for n in os.listdir(RELEASE_ARGS_DIR)
                       if n.endswith(".gn"))
        self.assertIn("linux-x64.gn", names)
        self.assertIn("linux-arm64.gn", names)
        return [(n, read(os.path.join(RELEASE_ARGS_DIR, n), "r"))
                for n in names]

    def test_templates_have_no_internal_reference(self):
        for name, text in self.templates():
            with self.subTest(template=name):
                self.assertEqual([], internal_references(text))

    def test_templates_carry_no_secret_and_no_import(self):
        for name, text in self.templates():
            with self.subTest(template=name):
                code = [line.split("#", 1)[0] for line in text.split("\n")]
                for line in code:
                    self.assertNotRegex(
                        line, r"\b(google_api_key|google_default_client_id|"
                        r"google_default_client_secret|phi_crash_upload_url)"
                        r"\s*=")
                    self.assertNotIn("import(", line)
                self.assertNotRegex(text, r"AIza|sentry_key|https?://")
                self.assertRegex(text, r"(?m)^#.*\bimport\(\)")

    def test_x64_template_is_an_official_static_build(self):
        args = template_args(dict(self.templates())["linux-x64.gn"])
        self.assertEqual("true", args.get("is_official_build"))
        self.assertEqual("false", args.get("is_component_build"))
        self.assertEqual("\"x64\"", args.get("target_cpu"))
        self.assertEqual("0", args.get("chrome_pgo_phase"))
        self.assertEqual("false", args.get("enable_widevine"))
        self.assertEqual("1", args.get("symbol_level"))
        self.assertEqual("false", args.get("use_debug_fission"))

    def test_arm64_template_is_an_official_static_build_without_icf(self):
        args = template_args(dict(self.templates())["linux-arm64.gn"])
        self.assertEqual("true", args.get("is_official_build"))
        self.assertEqual("false", args.get("is_component_build"))
        self.assertEqual("\"arm64\"", args.get("target_cpu"))
        self.assertEqual("0", args.get("chrome_pgo_phase"))
        self.assertEqual("false", args.get("enable_widevine"))
        self.assertEqual("1", args.get("symbol_level"))
        self.assertEqual("false", args.get("use_debug_fission"))
        self.assertEqual("false", args.get("use_icf"))

    def test_the_two_templates_differ_only_in_cpu_and_icf(self):
        templates = dict(self.templates())
        self.assertEqual([], template_drift(templates["linux-x64.gn"],
                                            templates["linux-arm64.gn"]))

    def test_template_drift_names_an_argument_only_one_side_sets(self):
        x64 = 'target_cpu = "x64"\nsymbol_level = 1\n'
        arm64 = 'target_cpu = "arm64"\nsymbol_level = 1\nuse_icf = false\n'
        self.assertEqual([], template_drift(x64, arm64))
        self.assertEqual(["symbol_level"],
                         template_drift(x64, arm64.replace("= 1", "= 2")))
        self.assertEqual(["is_debug"],
                         template_drift(x64 + "is_debug = false\n", arm64))
        self.assertEqual(["use_icf"],
                         template_drift(x64 + "use_icf = false\n", arm64))


def template_args(text):
    """The name = value lines of an args.gn template, as a dict."""
    return dict(re.findall(r"(?m)^(\w+) = (.+)$", text))


def template_drift(x64_text, arm64_text):
    """The names of the arguments the two templates set to different values
    (or that only one of them sets), other than target_cpu and use_icf,
    which only the arm64 template may set."""
    x64, arm64 = template_args(x64_text), template_args(arm64_text)
    drift = [name for name in set(x64) | set(arm64)
             if name not in ("target_cpu", "use_icf")
             and x64.get(name) != arm64.get(name)]
    if "use_icf" in x64:
        drift.append("use_icf")
    return sorted(drift)


class VmTestLayoutTest(LayoutBase):
    """A VM test tarball is never laid out into a release,
    and the layout of a test root is asked for with --vm-test."""

    # Choice: refused without --vm-test.
    def test_a_vm_test_tarball_is_refused_for_a_release(self):
        self.make("0.1.0", "x86_64",
                  extra=install_test.vm_test_extra("0.1.0"))
        self.make("0.1.0", "aarch64")
        res = self.refused()
        self.assertIn("VM_TEST", res.stderr)
        self.assertIn("phi-browser-0.1.0-x86_64.tar.gz", res.stderr)

    # Choice: --vm-test refuses a tarball without the marker.
    def test_vm_test_refuses_a_tarball_without_the_marker(self):
        self.make("0.1.0", "aarch64")
        res = self.refused("--vm-test", "--only-arch", "aarch64")
        self.assertIn("VM_TEST", res.stderr)

    # Choice: what install.sh needs with PHI_BROWSER_INSTALL_BASE
    # =<root> and --version <V>: install.sh and the release download path;
    # no "latest", no PUBLISH.txt: nothing of it is published.
    def test_the_test_root_holds_what_install_sh_fetches_and_nothing_else(self):
        self.make("0.1.0", "aarch64",
                  extra=install_test.vm_test_extra("0.1.0"))
        res = self.ok("--vm-test", "--only-arch", "aarch64")
        name = install_test.tarball_name("0.1.0", "aarch64")
        tree = self.tree()
        self.assertEqual(sorted([
            "install.sh", "releases", "releases/download",
            "releases/download/v0.1.0", "releases/download/v0.1.0/" + name,
            "releases/download/v0.1.0/" + name + ".sha256"]), sorted(tree))
        self.assertEqual("755", tree["install.sh"])
        self.assertEqual(read(INSTALL_SH),
                         read(os.path.join(self.out, "install.sh")))
        self.assertEqual(read(os.path.join(self.src, name)), read(
            os.path.join(self.out, "releases/download/v0.1.0", name)))
        self.assertIn("--version 0.1.0", res.stdout)
        self.assertIn("not a release", res.stdout)

    # Choice: the other checks still apply to a test root.
    def test_vm_test_still_checks_the_tarball(self):
        self.make("0.1.0", "aarch64",
                  extra=install_test.vm_test_extra("0.1.0"),
                  sha="0" * 64 + "  " +
                  install_test.tarball_name("0.1.0", "aarch64") + "\n")
        self.refused("--vm-test", "--only-arch", "aarch64")


class InstallScriptInstallsTheTestRootTest(install_test.InstallTestBase):
    """The test root, served from 127.0.0.1, is
    installed by its own install.sh with --version, and the install says it
    is a VM test build."""

    # Choice: installed from the test root with --version; the VM test line
    # above the two closing lines.
    def test_install_from_the_test_root(self):
        src = os.path.join(self.tmp, "src")
        out = os.path.join(self.tmp, "out")
        os.makedirs(src)
        data = install_test.tarball(
            "0.1.0", chrome=chrome_for("x86_64", self.tmp),
            extra=dict(install_test.vm_test_extra("0.1.0"),
                       **{"0.1.0/libbase.so": b"a component library\n"}))
        name = install_test.tarball_name("0.1.0")
        with open(os.path.join(src, name), "wb") as f:
            f.write(data)
        with open(os.path.join(src, name + ".sha256"), "w") as f:
            f.write("%s  %s\n" % (hashlib.sha256(data).hexdigest(), name))
        res = subprocess.run(
            [sys.executable, "-I", SCRIPT, "--out", out, "--vm-test",
             "--only-arch", "x86_64", src],
            capture_output=True, text=True, timeout=120, cwd=self.tmp)
        self.assertEqual(0, res.returncode, res.stdout + res.stderr)
        for dirpath, _, filenames in os.walk(out):
            for f in filenames:
                rel = os.path.relpath(os.path.join(dirpath, f), out)
                self.server.files[self.server.prefix + "/" + rel] = read(
                    os.path.join(dirpath, f))
        self.fake("uname", install_test.FAKE_UNAME)
        installed = self.ok(["--version", "0.1.0"],
                            script=os.path.join(out, "install.sh"),
                            FAKE_UNAME_M="x86_64", PATH=self.with_bin())
        self.assert_installed("0.1.0")
        self.assert_ends(installed.stdout,
                         install_test.VM_TEST_LINE,
                         "Phi Browser 0.1.0 was installed successfully.",
                         "Start it with: phi-browser")
        self.assertTrue(os.path.isfile(os.path.join(
            self.root, "versions/0.1.0/libbase.so")))


class InstallScriptAcceptsTheLayoutTest(install_test.InstallTestBase):
    """The layout is served from 127.0.0.1 under the paths GitHub would use
    and the real tools/install.sh installs from it."""

    def lay_out_and_serve(self):
        """Lays out a fake 0.1.0 release and serves its attachments under
        GitHub's paths; returns the output directory."""
        src = os.path.join(self.tmp, "src")
        out = os.path.join(self.tmp, "out")
        os.makedirs(src)
        for arch in ARCHES:
            data = install_test.tarball(
                "0.1.0", arch=arch, chrome=chrome_for(arch, self.tmp))
            name = install_test.tarball_name("0.1.0", arch)
            with open(os.path.join(src, name), "wb") as f:
                f.write(data)
            with open(os.path.join(src, name + ".sha256"), "w") as f:
                f.write("%s  %s\n" % (hashlib.sha256(data).hexdigest(), name))
        res = subprocess.run(
            [sys.executable, "-I", SCRIPT, "--out", out, src],
            capture_output=True, text=True, timeout=120, cwd=self.tmp)
        self.assertEqual(0, res.returncode, res.stdout + res.stderr)
        release = os.path.join(out, "release-v0.1.0")
        for name in os.listdir(release):
            self.server.files["%s/releases/download/v0.1.0/%s" % (
                self.server.prefix, name)] = read(os.path.join(release, name))
        self.server.files[self.server.prefix +
                          "/releases/latest/download/VERSION"] = read(
                              os.path.join(release, "VERSION"))
        self.fake("uname", install_test.FAKE_UNAME)
        return out

    def test_install_from_the_laid_out_release(self):
        out = self.lay_out_and_serve()
        # The script of the layout's repo/ part, not tools/install.sh.
        installed = self.ok(script=os.path.join(out, "repo", "install.sh"),
                            FAKE_UNAME_M="x86_64")
        self.assertIn("0.1.0", installed.stdout)
        self.assert_installed("0.1.0")
        # Its requests: the latest VERSION, then the tarball and its sum.
        name = install_test.tarball_name("0.1.0")
        self.assertEqual(sorted([
            self.server.prefix + "/releases/latest/download/VERSION",
            "%s/releases/download/v0.1.0/%s" % (self.server.prefix, name),
            "%s/releases/download/v0.1.0/%s.sha256" % (self.server.prefix,
                                                       name)]),
            sorted(self.server.requests))

    def test_an_arm_machine_gets_the_aarch64_tarball(self):
        out = self.lay_out_and_serve()
        self.ok(script=os.path.join(out, "repo", "install.sh"),
                FAKE_UNAME_M="aarch64")
        self.assertIn("%s/releases/download/v0.1.0/%s" % (
            self.server.prefix, install_test.tarball_name("0.1.0",
                                                          "aarch64")),
            self.server.requests)


if __name__ == "__main__":
    unittest.main()
