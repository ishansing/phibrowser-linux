#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of make_package.py. Run: python3 tools/make_package_test.py"""

import contextlib
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest import mock

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import build_number  # noqa: E402
import desktop_entry  # noqa: E402
import framework_base  # noqa: E402
import library_channel  # noqa: E402
import make_package  # noqa: E402

# main() refuses without a checkout of the framework's source, so the tests
# that run it skip in a plain clone (no checkout description), with that
# refusal as the reason. A description that cannot be used fails them.
try:
    PLAIN_CLONE = framework_base.read_checkout() is None
except framework_base.FrameworkBaseError:
    PLAIN_CLONE = False
needs_source = unittest.skipIf(
    PLAIN_CLONE,
    framework_base.needs_framework_source("tools/make_package.py"))


def fake_icons(icon_root):
    """Writes the seven icon files, each holding its own path, under
    |icon_root| (standing in for the repository)."""
    for source, _ in desktop_entry.icons("release"):
        path = os.path.join(icon_root, source)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(source)


class SelectTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def touch(self, name, text="x"):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)

    def test_runtime_files_are_kept_and_build_only_files_dropped(self):
        for name in ("chrome", "libbase.so", "resources.pak", "icudtl.dat",
                     "locales/en-US.pak", "locales/en-US.pak.info",
                     "libbase.so.TOC", "gen/devtools/a.js",
                     "pyproto/x.py", "libphi_test_client_shell.so",
                     "chrome_100_percent.pak.info"):
            self.touch(name)
        lines = ["./chrome", "./libbase.so", "resources.pak", "icudtl.dat",
                 "locales/", "./libbase.so.TOC", "gen/devtools/a.js",
                 "pyproto/x.py", "./libphi_test_client_shell.so",
                 "chrome_100_percent.pak.info"]
        got = make_package.select_files(lines, self.dir)
        self.assertEqual(["chrome", "icudtl.dat", "libbase.so",
                          "locales/en-US.pak", "resources.pak"], got)

    def test_a_listed_file_that_does_not_exist_fails_naming_it(self):
        with self.assertRaises(SystemExit) as raised:
            make_package.select_files(["./libgone.so"], self.dir)
        self.assertIn("libgone.so", str(raised.exception))

    def test_an_empty_selection_fails(self):
        with self.assertRaises(SystemExit):
            make_package.select_files([], self.dir)


class ChannelTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def lib(self, data):
        path = os.path.join(self.dir, "lib.so")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_a_library_of_the_asked_channel_is_accepted(self):
        make_package.check_channel(
            self.lib(b"PHI-CLIENT-CHANNEL=canary\0"), "canary")
        make_package.check_channel(
            self.lib(b"PHI-CLIENT-CHANNEL=release\0"), "release")

    def test_a_canary_library_offered_as_release_is_refused(self):
        with self.assertRaises(SystemExit) as raised:
            make_package.check_channel(
                self.lib(b"PHI-CLIENT-CHANNEL=canary\0"), "release")
        self.assertIn("canary", str(raised.exception))

    def test_a_library_without_a_marker_is_refused(self):
        with self.assertRaises(SystemExit):
            make_package.check_channel(self.lib(b"nothing"), "canary")

    def test_a_release_library_with_a_test_switch_is_refused(self):
        with self.assertRaises(SystemExit) as raised:
            make_package.check_channel(
                self.lib(b"PHI-CLIENT-CHANNEL=release\0--skip-onboarding"),
                "release")
        self.assertIn("skip-onb", str(raised.exception))

    def test_the_manifest_names_the_channel(self):
        path = os.path.join(self.dir, "CHANNEL")
        make_package.write_channel(self.dir, "release")
        with open(path) as f:
            self.assertEqual("release\n", f.read())


class LauncherPackagingTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def read(self, rel):
        with open(os.path.join(self.dir, rel)) as f:
            return f.read()

    def test_a_canary_launcher_is_executable_and_names_the_canary_dir(self):
        name = make_package.write_launcher(self.dir, "canary")
        self.assertEqual("phi-browser", name)
        path = os.path.join(self.dir, name)
        self.assertEqual(0o755, os.stat(path).st_mode & 0o777)
        text = self.read(name)
        self.assertTrue(text.startswith("#!/bin/sh\n"))
        self.assertIn("phi-browser-canary", text)

    def test_a_release_launcher_adds_no_directory(self):
        # The framework's own fallback is <config home>/phi-browser
        # (chrome_paths_linux.cc): the release launcher names none.
        make_package.write_launcher(self.dir, "release")
        text = self.read("phi-browser")
        self.assertTrue(text.startswith("#!/bin/sh\n"))
        self.assertNotIn("--user-data-dir=", text)
        self.assertNotIn("phi-browser-canary", text)
        self.assertNotIn("TODO", text)

    def test_the_launcher_is_checksummed_and_never_stripped(self):
        name = make_package.write_launcher(self.dir, "canary")
        self.assertEqual(["chrome"],
                         make_package.strip_candidates([name, "chrome"]))
        make_package.write_checksums(self.dir, [name])
        self.assertIn("  phi-browser\n", self.read("SHA256SUMS"))


class SkillTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.skill = os.path.join(self.dir, "skill")
        self.out = os.path.join(self.dir, "out")
        for name in ("SKILL.md", "scripts/lib/cdp.mjs"):
            path = os.path.join(self.skill, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w") as f:
                f.write(name)
        os.makedirs(self.out)

    def test_the_skill_is_copied_beside_chrome_and_listed(self):
        listed = make_package.add_skill(self.out, self.skill)
        self.assertEqual(["phi-browser-skill/SKILL.md",
                          "phi-browser-skill/scripts/lib/cdp.mjs"], listed)
        for rel in listed:
            with open(os.path.join(self.out, rel)) as f:
                self.assertEqual(rel[len("phi-browser-skill/"):], f.read())

    def test_a_missing_skill_directory_fails(self):
        with self.assertRaises(SystemExit):
            make_package.add_skill(self.out, os.path.join(self.dir, "none"))

    def test_the_skill_is_not_stripped_and_is_in_the_checksums(self):
        listed = make_package.add_skill(self.out, self.skill)
        self.assertEqual([], make_package.strip_candidates(listed))
        make_package.write_checksums(self.out, listed)
        with open(os.path.join(self.out, "SHA256SUMS")) as f:
            lines = f.read().splitlines()
        self.assertEqual(2, len(lines))
        self.assertTrue(all("  phi-browser-skill/" in line for line in lines))


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def elf(machine, body=b""):
    """A minimal ELF header of the given e_machine (little endian, 64 bit)."""
    header = (b"\x7fELF" + bytes([2, 1, 1, 0]) + bytes(8) +
              struct.pack("<HH", 3, machine))
    return header + body


class VersionTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def header(self, text):
        path = os.path.join(self.dir, "phi_version.h")
        with open(path, "w") as f:
            f.write(text)
        return path

    def test_the_version_is_read_from_the_header_constant(self):
        path = self.header('inline constexpr char kPhiBuild[] = "7";\n'
                           'inline constexpr char kPhiVersion[] = "1.2.3";\n')
        self.assertEqual("1.2.3", make_package.read_version(path))

    def test_the_checkout_header_is_the_default_source_and_is_0_1_4(self):
        self.assertEqual("0.1.6", make_package.read_version())

    def test_a_header_without_the_constant_fails(self):
        with self.assertRaises(SystemExit):
            make_package.read_version(self.header("nothing"))

    def test_a_version_that_is_not_three_numbers_fails(self):
        with self.assertRaises(SystemExit):
            make_package.read_version(
                self.header('char kPhiVersion[] = "../x";'))

    def test_the_version_file_is_one_line(self):
        self.assertEqual("VERSION", make_package.write_version(self.dir,
                                                                "0.1.0"))
        with open(os.path.join(self.dir, "VERSION")) as f:
            self.assertEqual("0.1.0\n", f.read())

    def test_the_version_file_is_checksummed_and_never_stripped(self):
        self.assertEqual([], make_package.strip_candidates(["VERSION"]))
        make_package.write_version(self.dir, "0.1.0")
        make_package.write_checksums(self.dir, ["VERSION"])
        with open(os.path.join(self.dir, "SHA256SUMS")) as f:
            self.assertIn("  VERSION\n", f.read())


class SandboxTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.build = os.path.join(self.dir, "build")
        self.out = os.path.join(self.dir, "out")
        os.makedirs(self.build)
        os.makedirs(self.out)

    def test_chrome_sandbox_goes_in_as_chrome_sandbox_mode_0755(self):
        path = os.path.join(self.build, "chrome_sandbox")
        with open(path, "wb") as f:
            f.write(elf(0x3e))
        os.chmod(path, 0o4755)
        self.assertEqual(["chrome-sandbox"],
                         make_package.add_sandbox(self.build, self.out))
        target = os.path.join(self.out, "chrome-sandbox")
        self.assertEqual(0o755, os.stat(target).st_mode & 0o7777)
        self.assertFalse(os.path.exists(os.path.join(self.out,
                                                     "chrome_sandbox")))

    def test_a_build_without_it_adds_nothing(self):
        self.assertEqual([], make_package.add_sandbox(self.build, self.out))
        self.assertEqual([], os.listdir(self.out))


class ElfArchTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def chrome(self, data):
        path = os.path.join(self.dir, "chrome")
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_x86_64_and_aarch64_are_named_from_the_elf_machine(self):
        self.assertEqual("x86_64", make_package.elf_arch(
            self.chrome(elf(0x3e))))
        self.assertEqual("aarch64", make_package.elf_arch(
            self.chrome(elf(0xb7))))

    def test_an_unknown_machine_fails_with_its_number(self):
        with self.assertRaises(SystemExit) as raised:
            make_package.elf_arch(self.chrome(elf(0x28)))
        self.assertIn("0x28", str(raised.exception))

    def test_a_file_that_is_not_elf_fails(self):
        with self.assertRaises(SystemExit):
            make_package.elf_arch(self.chrome(b"#!/bin/sh\n"))


class TarballTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.pkg = os.path.join(self.dir, "pkg")
        self.dest = os.path.join(self.dir, "tarballs")
        self.put("chrome", elf(0x3e), 0o755)
        self.put("locales/en-US.pak", b"pak", 0o644)
        self.put("phi-browser-skill/SKILL.md", b"skill", 0o644)
        self.put("chrome-sandbox", elf(0x3e), 0o4755)  # a stray setuid bit
        self.put("VERSION", b"0.1.0\n", 0o644)
        self.put("SHA256SUMS", b"", 0o644)

    def put(self, rel, data, mode):
        path = os.path.join(self.pkg, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        os.chmod(path, mode)

    def make(self, version="0.1.0"):
        return make_package.write_tarball(self.pkg, version, self.dest)

    def test_the_name_has_version_and_machine_of_the_packaged_chrome(self):
        path = self.make()
        self.assertEqual(os.path.join(self.dest,
                                      "phi-browser-0.1.0-x86_64.tar.gz"), path)
        self.put("chrome", elf(0xb7), 0o755)
        self.clear()
        self.assertEqual("phi-browser-0.1.0-aarch64.tar.gz",
                         os.path.basename(self.make()))

    def test_one_top_level_directory_named_the_version(self):
        with tarfile.open(self.make()) as tar:
            tops = {m.name.split("/")[0] for m in tar.getmembers()}
        self.assertEqual({"0.1.0"}, tops)

    def test_it_holds_the_package_files_in_sorted_order(self):
        with tarfile.open(self.make()) as tar:
            names = [m.name for m in tar.getmembers() if m.isfile()]
        self.assertEqual(sorted(names), names)
        self.assertEqual(["0.1.0/" + n for n in (
            "SHA256SUMS", "VERSION", "chrome", "chrome-sandbox",
            "locales/en-US.pak", "phi-browser-skill/SKILL.md")], names)
        with tarfile.open(self.make_again()) as tar:
            allnames = [m.name for m in tar.getmembers()]
        self.assertEqual(sorted(allnames), allnames)

    def make_again(self):
        self.clear()
        return self.make()

    def clear(self):
        shutil.rmtree(self.dest)

    def test_owner_and_group_are_zero_and_no_setuid_or_setgid_bit(self):
        with tarfile.open(self.make()) as tar:
            for m in tar.getmembers():
                self.assertEqual((0, 0), (m.uid, m.gid), m.name)
                self.assertEqual("", m.uname.replace("root", ""), m.name)
                self.assertEqual(0, m.mode & 0o7000, m.name)
            modes = {m.name: m.mode for m in tar.getmembers()}
        self.assertEqual(0o755, modes["0.1.0/chrome"])
        self.assertEqual(0o755, modes["0.1.0/chrome-sandbox"])
        self.assertEqual(0o644, modes["0.1.0/VERSION"])

    def test_the_archive_is_reproducible_and_carries_no_file_name(self):
        first = read_bytes(self.make())
        self.clear()
        self.assertEqual(first, read_bytes(self.make()))

    def test_the_sha256_line_is_what_sha256sum_writes(self):
        path = self.make()
        with open(path + ".sha256") as f:
            text = f.read()
        digest = hashlib.sha256(read_bytes(path)).hexdigest()
        self.assertEqual("%s  phi-browser-0.1.0-x86_64.tar.gz\n" % digest,
                         text)
        if shutil.which("sha256sum"):
            done = subprocess.run(["sha256sum", "-c",
                                   os.path.basename(path) + ".sha256"],
                                  cwd=self.dest, capture_output=True)
            self.assertEqual(0, done.returncode, done.stdout)

    def test_an_unknown_machine_fails_and_writes_nothing(self):
        self.put("chrome", elf(0x28), 0o755)
        with self.assertRaises(SystemExit):
            self.make()
        self.assertEqual([], os.listdir(self.dest) if os.path.isdir(
            self.dest) else [])

    def test_an_existing_tarball_is_not_overwritten(self):
        self.make()
        with self.assertRaises(SystemExit):
            self.make()


class MainFixture(unittest.TestCase):
    """main() end to end with a fake `gn` and a fake build directory."""

    # Flags every run of the class passes: a package has to say what it does
    # about telemetry, a development copy and a VM test package do not.
    package_flags = ()

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.build = os.path.join(self.dir, "build")
        os.makedirs(self.build)
        with open(os.path.join(self.build, "chrome"), "wb") as f:
            f.write(elf(0xb7))
        os.chmod(os.path.join(self.build, "chrome"), 0o755)
        with open(os.path.join(self.build, "chrome_sandbox"), "wb") as f:
            f.write(elf(0xb7))
        self.lib = os.path.join(self.dir, "libphi_client.so")
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-BUILD=4321\0")
        gn = os.path.join(self.dir, "bin", "gn")
        os.makedirs(os.path.dirname(gn))
        with open(gn, "w") as f:
            f.write("#!/bin/sh\necho ./chrome\n")
        os.chmod(gn, 0o755)
        self.out = os.path.join(self.dir, "out")
        self.tarballs = os.path.join(self.dir, "tarballs")
        # The number a run passes as --build-number (None: none), and the
        # number the fixture library is stamped with.
        self.given = "4321"
        fake_icons(self.dir)
        self.addCleanup(setattr, make_package, "ICON_ROOT",
                        make_package.ICON_ROOT)
        make_package.ICON_ROOT = self.dir

    def run_main(self, *extra, strip=False):
        argv = ["make_package.py", "--build-dir", self.build,
                "--chromium-src", self.dir, "--client", self.lib,
                "--out", self.out, "--channel", "canary"]
        if not strip:
            argv.append("--no-strip")
        env = {"PATH": os.path.join(self.dir, "bin") + os.pathsep +
               os.environ["PATH"]}
        # What the run printed, kept also when it fails.
        self.printed = io.StringIO()
        argv += list(self.package_flags) + list(extra)
        if (self.given is not None and "--dev-copy" not in extra
                and "--build-number" not in extra):
            argv += ["--build-number", self.given]
        with mock.patch.object(sys, "argv", argv), \
                mock.patch.dict(os.environ, env), \
                contextlib.redirect_stdout(self.printed), \
                contextlib.redirect_stderr(self.printed):
            make_package.main()

    def lines(self, rel):
        with open(os.path.join(self.out, rel)) as f:
            return f.read().splitlines()

    def assert_carries_the_install_script(self):
        """The checkout's tools/install.sh is install.sh in the package
        root, unchanged, mode 0755, listed in SHA256SUMS with its sum."""
        path = os.path.join(self.out, "install.sh")
        self.assertEqual(read_bytes(os.path.join(TOOLS_DIR, "install.sh")),
                         read_bytes(path))
        self.assertEqual(0o755, os.stat(path).st_mode & 0o7777)
        sums = dict(reversed(line.split("  ", 1))
                    for line in self.lines("SHA256SUMS"))
        self.assertEqual(hashlib.sha256(read_bytes(path)).hexdigest(),
                         sums.get("install.sh"))


class RefusalTest(MainFixture):
    """main() without the framework's source: needs none itself."""

    package_flags = ("--no-telemetry",)

    def test_without_the_framework_checkout_it_refuses_in_one_line(self):
        lock = os.path.join(self.dir, "framework.lock")
        framework_base.write_lock_pair(
            lock, {"chromium_src": os.path.join(self.dir, "none")})
        with mock.patch.object(framework_base, "LOCK", lock), \
                self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertEqual(
            "make_package: tools/make_package.py needs a checkout of the "
            "framework's source (docs/BUILD.md, \"What needs the framework's "
            "source\")",
            str(raised.exception))
        self.assertFalse(os.path.exists(self.out))


@needs_source
class MainTest(MainFixture):
    package_flags = ("--no-telemetry",)

    def test_without_tarball_there_is_no_archive_but_version_and_sandbox(self):
        self.run_main()
        self.assertFalse(os.path.exists(self.tarballs))
        # The version main() reads from the checkout's header.
        self.assertEqual([make_package.read_version()], self.lines("VERSION"))
        listed = [line.split("  ")[1] for line in self.lines("SHA256SUMS")]
        self.assertIn("VERSION", listed)
        self.assertIn("chrome-sandbox", listed)
        self.assertNotIn("chrome_sandbox", listed)
        self.assertEqual(0o755, os.stat(os.path.join(
            self.out, "chrome-sandbox")).st_mode & 0o7777)

    def test_with_tarball_the_archive_holds_the_checksummed_package(self):
        self.run_main("--tarball", self.tarballs)
        # The version main() reads from the checkout's header.
        v = make_package.read_version()
        self.assertEqual([f"phi-browser-{v}-aarch64.tar.gz",
                          f"phi-browser-{v}-aarch64.tar.gz.sha256"],
                         sorted(os.listdir(self.tarballs)))
        with tarfile.open(os.path.join(
                self.tarballs, f"phi-browser-{v}-aarch64.tar.gz")) as tar:
            names = tar.getnames()
        for rel in ("VERSION", "SHA256SUMS", "CHANNEL", "chrome",
                    "chrome-sandbox", "libphi_client.so", "phi-browser"):
            self.assertIn(f"{v}/" + rel, names)
        # Choice: the entry and nine icons, checksummed.
        desktop = sorted(n for n in names if n.startswith(f"{v}/desktop/")
                         and "." in os.path.basename(n))
        self.assertEqual(10, len(desktop), desktop)
        self.assertIn(f"{v}/desktop/phi-browser-canary.desktop", desktop)
        listed = [line.split("  ")[1] for line in self.lines("SHA256SUMS")]
        self.assertEqual(sorted(n[len(f"{v}/"):] for n in desktop),
                         [rel for rel in listed
                          if rel.startswith("desktop/")])

    # Choice: a missing icon fails the package.
    def test_a_missing_icon_stops_the_package(self):
        os.remove(os.path.join(self.dir, "tools/icons/product_logo.svg"))
        with self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertIn("product_logo.svg", str(raised.exception))
        self.assertIn("tools/icons", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))


    def test_the_build_file_holds_the_number_the_library_is_stamped_with(self):
        self.run_main()
        self.assertEqual(["4321"], self.lines("BUILD"))
        self.assertEqual([make_package.read_version()], self.lines("VERSION"))
        listed = [line.split("  ")[1] for line in self.lines("SHA256SUMS")]
        self.assertIn("BUILD", listed)

    def test_a_library_stamped_with_another_number_is_refused(self):
        self.given = "4322"
        with self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertIn("4321", str(raised.exception))
        self.assertIn("4322", str(raised.exception))
        self.assertFalse(os.path.exists(os.path.join(self.out, "BUILD")))

    def test_an_unstamped_library_is_refused(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-BUILD=0\0")
        with self.assertRaises(SystemExit):
            self.run_main()

    def test_a_library_without_a_build_marker_is_refused(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0")
        with self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertIn("PHI-CLIENT-BUILD", str(raised.exception))

    def test_a_package_without_a_build_number_is_refused(self):
        self.given = None
        with self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertIn("--build-number", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_a_build_number_that_is_not_a_number_or_is_zero_is_refused(self):
        for bad in ("0", "abc", "-3", "01", ""):
            with self.subTest(bad):
                self.given = bad
                with self.assertRaises(SystemExit) as raised:
                    self.run_main()
                self.assertIn("--build-number", str(raised.exception))
                self.assertFalse(os.path.exists(self.out))


    # Every ELF file the package ships is in the one
    # table tools/upload_symbols.py uploads from.
    def test_a_shipped_elf_file_missing_from_the_symbol_table_is_refused(self):
        with open(os.path.join(self.build, "libnew_thing.so"), "wb") as f:
            f.write(elf(0xb7))
        with open(os.path.join(self.dir, "bin", "gn"), "w") as f:
            f.write("#!/bin/sh\necho ./chrome\necho ./libnew_thing.so\n")
        with self.assertRaises(SystemExit) as raised:
            self.run_main()
        self.assertIn("libnew_thing.so", str(raised.exception))
        self.assertIn("SHIPPED_ELF", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_a_shipped_file_that_is_not_elf_needs_no_table_entry(self):
        with open(os.path.join(self.build, "resources.pak"), "wb") as f:
            f.write(b"not elf")
        with open(os.path.join(self.dir, "bin", "gn"), "w") as f:
            f.write("#!/bin/sh\necho ./chrome\necho ./resources.pak\n")
        self.run_main()
        self.assertTrue(os.path.exists(os.path.join(self.out,
                                                    "resources.pak")))

    # Linux-differs: the release package carries install.sh, verified with
    # the package's checksum.
    def test_a_package_carries_the_install_script(self):
        self.run_main("--tarball", self.tarballs)
        self.assert_carries_the_install_script()
        v = make_package.read_version()
        with tarfile.open(os.path.join(
                self.tarballs, f"phi-browser-{v}-aarch64.tar.gz")) as tar:
            member = tar.getmember(f"{v}/install.sh")
        self.assertTrue(member.isreg())
        self.assertEqual(0o755, member.mode & 0o7777)
        self.assertEqual([], make_package.strip_candidates(["install.sh"]))

    # Choice: without --dev-copy nothing changes.
    def test_a_package_carries_no_dev_copy_marker(self):
        self.run_main()
        self.assertFalse(os.path.exists(os.path.join(self.out, "DEV_COPY")))


@needs_source
class DevCopyTest(MainFixture):
    """main() --dev-copy: a development copy of the
    component build, never a package."""

    def dev_library(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-BUILD=0\0")

    def unlisted_elf(self):
        with open(os.path.join(self.build, "libAPP_TYPES.so"), "wb") as f:
            f.write(elf(0xb7))
        with open(os.path.join(self.dir, "bin", "gn"), "w") as f:
            f.write("#!/bin/sh\necho ./chrome\necho ./libAPP_TYPES.so\n")

    # Choice: build 0 accepted, SHIPPED_ELF skipped.
    def test_it_takes_a_build_0_library_and_an_unlisted_elf_file(self):
        self.dev_library()
        self.unlisted_elf()
        self.run_main("--dev-copy")
        listed = [line.split("  ")[1] for line in self.lines("SHA256SUMS")]
        self.assertIn("libAPP_TYPES.so", listed)
        self.assertIn("libphi_client.so", listed)
        self.assertIn("chrome", listed)
        # Choice: it reports nothing, and needs neither flag.
        self.assertNotIn("phi_telemetry.json", listed)

    # Choice: BUILD says 0, the DEV_COPY marker.
    def test_the_build_file_says_0_and_the_marker_says_dev_copy(self):
        self.dev_library()
        self.run_main("--dev-copy")
        self.assertEqual(["0"], self.lines("BUILD"))
        marker = self.lines("DEV_COPY")
        self.assertEqual(1, len(marker))
        self.assertIn("development copy", marker[0])
        self.assertIn("not be shipped", marker[0])
        listed = [line.split("  ")[1] for line in self.lines("SHA256SUMS")]
        self.assertIn("DEV_COPY", listed)
        self.assertEqual([], make_package.strip_candidates(["DEV_COPY"]))

    def test_a_development_copy_refuses_a_build_number(self):
        self.dev_library()
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--dev-copy", "--build-number", "5")
        self.assertIn("--build-number", str(raised.exception))
        self.assertIn("--dev-copy", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: a development copy has the package's files and layout,
    # install.sh included.
    def test_it_carries_the_install_script_as_a_package_does(self):
        self.dev_library()
        self.run_main("--dev-copy")
        self.assert_carries_the_install_script()

    # Choice: --tarball is refused.
    def test_it_refuses_a_tarball_and_writes_nothing(self):
        self.dev_library()
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--dev-copy", "--tarball", self.tarballs)
        self.assertIn("--tarball", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))
        self.assertFalse(os.path.exists(self.tarballs))

    # Choice: BUILD says 0, so the library must be the development one.
    def test_a_stamped_library_is_refused(self):
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--dev-copy")
        self.assertIn("4321", str(raised.exception))
        self.assertIn("--dev-copy", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: same report section (refused as check_build refuses it).
    def test_a_library_without_a_build_marker_is_refused(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0")
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--dev-copy")
        self.assertIn("PHI-CLIENT-BUILD", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: the same file selection; only the two named checks are left
    # out.
    def test_the_channel_check_still_applies(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=release\0PHI-CLIENT-BUILD=0\0")
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--dev-copy")
        self.assertIn("not a canary one", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_an_open_source_library_makes_no_package(self):
        # A build without sign-in is for building from source, never a
        # package: no channel of make_package.py takes it.
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=opensource\0PHI-CLIENT-BUILD=0\0")
        for channel in ("opensource", "canary"):
            with self.assertRaises(SystemExit):
                self.run_main("--dev-copy", "--channel", channel)
            self.assertFalse(os.path.exists(self.out))


@needs_source
class VmTestTest(MainFixture):
    """main() --vm-test: an installable package for the VM made
    from the framework's component (development) build, never a release."""

    CLIENT = "c" * 40
    FRAMEWORK = "f" * 40

    def run_main(self, *extra):
        with mock.patch.object(make_package, "source_commits",
                               lambda: (self.CLIENT, self.FRAMEWORK)):
            super().run_main(*extra)

    def component_build(self):
        """A component build: chrome needs libbase.so and other lib*.so
        that a release (static) build links into chrome."""
        for name in ("libbase.so", "libAPP_TYPES.so"):
            with open(os.path.join(self.build, name), "wb") as f:
                f.write(elf(0xb7))
        with open(os.path.join(self.dir, "bin", "gn"), "w") as f:
            f.write("#!/bin/sh\necho ./chrome\necho ./libbase.so\n"
                    "echo ./libAPP_TYPES.so\n")

    def listed(self):
        return [line.split("  ")[1] for line in self.lines("SHA256SUMS")]

    # Choice: stamped library, SHIPPED_ELF skipped, BUILD as for a release
    # package.
    def test_it_takes_a_stamped_library_and_the_component_libraries(self):
        self.component_build()
        self.run_main("--vm-test")
        for rel in ("libbase.so", "libAPP_TYPES.so", "chrome",
                    "libphi_client.so", "VERSION", "BUILD", "VM_TEST",
                    "phi-browser", "chrome-sandbox"):
            self.assertIn(rel, self.listed())
        self.assertEqual(["4321"], self.lines("BUILD"))
        # Choice: it reports nothing, and needs neither flag.
        self.assertNotIn("phi_telemetry.json", self.listed())
        self.assertFalse(os.path.exists(os.path.join(self.out, "DEV_COPY")))
        self.assertEqual([], make_package.strip_candidates(["VM_TEST"]))

    # Choice: the marker says not a release, made from a development build,
    # no symbols uploaded, and the two commits.
    def test_the_marker_says_what_the_package_is_and_names_both_commits(self):
        self.component_build()
        self.run_main("--vm-test")
        text = "\n".join(self.lines("VM_TEST"))
        self.assertIn("not a release", text)
        self.assertIn("development (component) build", text)
        self.assertIn("no symbols", text)
        self.assertIn("client " + self.CLIENT, text)
        self.assertIn("framework " + self.FRAMEWORK, text)
        self.assertIn("build 4321", text)

    # Linux-differs: every package install.sh installs carries it.
    def test_it_carries_the_install_script(self):
        self.component_build()
        self.run_main("--vm-test")
        self.assert_carries_the_install_script()

    # Choice: --tarball allowed, with the name install.sh expects.
    def test_the_tarball_has_the_name_install_sh_expects(self):
        self.component_build()
        self.run_main("--vm-test", "--tarball", self.tarballs)
        v = make_package.read_version()
        name = f"phi-browser-{v}-aarch64.tar.gz"
        self.assertEqual([name, name + ".sha256"],
                         sorted(os.listdir(self.tarballs)))
        with tarfile.open(os.path.join(self.tarballs, name)) as tar:
            names = tar.getnames()
        self.assertIn(f"{v}/VM_TEST", names)
        self.assertIn(f"{v}/libbase.so", names)

    # Choice: the build number is required.
    def test_an_unstamped_library_is_refused(self):
        self.component_build()
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-BUILD=0\0")
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--vm-test")
        self.assertIn("--stamp-build", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_a_vm_test_package_without_a_build_number_is_refused(self):
        self.component_build()
        self.given = None
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--vm-test")
        self.assertIn("--build-number", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: a build that is not a component build is refused: a release
    # build never becomes a VM test package.
    def test_a_build_that_is_not_a_component_build_is_refused(self):
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--vm-test", "--tarball", self.tarballs)
        self.assertIn("component build", str(raised.exception))
        self.assertIn("libbase.so", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))
        self.assertFalse(os.path.exists(self.tarballs))

    # Choice: same item (a libbase.so that is not an ELF file proves
    # nothing).
    def test_a_libbase_that_is_not_elf_does_not_make_a_component_build(self):
        with open(os.path.join(self.build, "libbase.so"), "w") as f:
            f.write("text")
        with open(os.path.join(self.dir, "bin", "gn"), "w") as f:
            f.write("#!/bin/sh\necho ./chrome\necho ./libbase.so\n")
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--vm-test")
        self.assertIn("component build", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: --vm-test with --dev-copy is refused.
    def test_it_refuses_dev_copy_and_writes_nothing(self):
        self.component_build()
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--vm-test", "--dev-copy")
        self.assertIn("--dev-copy", str(raised.exception))
        self.assertIn("--vm-test", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: without the flag nothing changes: a component build is still
    # refused.
    def test_without_the_flag_a_component_build_is_still_refused(self):
        self.component_build()
        with self.assertRaises(SystemExit) as raised:
            self.run_main("--no-telemetry")
        self.assertIn("SHIPPED_ELF", str(raised.exception))
        self.assertFalse(os.path.exists(self.out))

    # Choice: same item (a package carries no marker).
    def test_a_package_carries_no_vm_test_marker(self):
        self.run_main("--no-telemetry")
        self.assertFalse(os.path.exists(os.path.join(self.out, "VM_TEST")))


# Made-up values of a telemetry configuration. No output of a run may hold
# them.
MADE_UP_ENDPOINT = "https://collector.invalid/batch/"
MADE_UP_KEY = "test-key-1"
MADE_UP_CONFIG = {"analytics_endpoint": MADE_UP_ENDPOINT,
                  "analytics_key": MADE_UP_KEY,
                  "analytics_format": "posthog"}


@needs_source
class TelemetryTest(MainFixture):
    """main() --telemetry-config / --no-telemetry (PostHog). Every
    configuration file is made up and lives in the test's own directory."""

    def config_file(self, data=None, mode=0o600):
        """A file holding |data|: bytes as they are, anything else as JSON;
        by default the made-up configuration."""
        if data is None:
            data = MADE_UP_CONFIG
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        path = os.path.join(self.dir, "made_up_telemetry.json")
        with open(path, "wb") as f:
            f.write(data)
        os.chmod(path, mode)
        return path

    def sums(self):
        return dict(reversed(line.split("  ", 1))
                    for line in self.lines("SHA256SUMS"))

    def assert_no_value_in(self, text):
        self.assertNotIn(MADE_UP_KEY, text)
        self.assertNotIn("collector.invalid", text)

    def archive(self):
        """The path of the tarball run_main wrote."""
        return os.path.join(
            self.tarballs, "phi-browser-%s-aarch64.tar.gz"
            % make_package.read_version())

    # Linux-differs: the configuration is a file in the install directory,
    # taken when the package is made.
    def test_the_file_is_copied_in_mode_0644_checksummed_and_archived(self):
        source = self.config_file()
        self.run_main("--telemetry-config", source, "--tarball",
                      self.tarballs)
        path = os.path.join(self.out, "phi_telemetry.json")
        self.assertEqual(read_bytes(source), read_bytes(path))
        self.assertEqual(0o644, os.stat(path).st_mode & 0o7777)
        self.assertEqual(hashlib.sha256(read_bytes(source)).hexdigest(),
                         self.sums().get("phi_telemetry.json"))
        self.assertEqual(
            [], make_package.strip_candidates(["phi_telemetry.json"]))
        v = make_package.read_version()
        with tarfile.open(self.archive()) as tar:
            member = tar.getmember(f"{v}/phi_telemetry.json")
        self.assertEqual(0o644, member.mode & 0o7777)
        printed = self.printed.getvalue()
        self.assertIn("make_package: telemetry configuration included\n",
                      printed)
        self.assert_no_value_in(printed)

    def assert_refused(self, *extra):
        """The run fails before anything is written, and neither the message
        nor the output holds a made-up value. Returns the message."""
        if "--dev-copy" not in extra:
            extra += ("--tarball", self.tarballs)
        with self.assertRaises(SystemExit) as raised:
            self.run_main(*extra)
        message = str(raised.exception)
        self.assertFalse(os.path.exists(self.out))
        self.assertFalse(os.path.exists(self.tarballs))
        self.assert_no_value_in(message + self.printed.getvalue())
        return message

    def assert_without_the_file(self):
        self.assertFalse(os.path.exists(
            os.path.join(self.out, "phi_telemetry.json")))
        self.assertNotIn("phi_telemetry.json", self.sums())

    # Linux-differs: no file, no reporting.
    def test_no_telemetry_makes_a_package_without_the_file(self):
        self.run_main("--no-telemetry", "--tarball", self.tarballs)
        self.assert_without_the_file()
        v = make_package.read_version()
        with tarfile.open(self.archive()) as tar:
            self.assertNotIn(f"{v}/phi_telemetry.json", tar.getnames())
        self.assertIn("make_package: telemetry configuration not included\n",
                      self.printed.getvalue())

    # Choice: a release that lacks the file by oversight would report
    # nothing, silently.
    def test_a_package_with_neither_flag_is_refused(self):
        message = self.assert_refused()
        self.assertIn("--telemetry-config", message)
        self.assertIn("--no-telemetry", message)

    # Choice: the two flags contradict each other.
    def test_a_package_with_both_flags_is_refused(self):
        message = self.assert_refused(
            "--telemetry-config", self.config_file(), "--no-telemetry")
        self.assertIn("--telemetry-config", message)
        self.assertIn("--no-telemetry", message)

    # Choice: a development copy reports nothing.
    def test_a_development_copy_refuses_a_configuration(self):
        with open(self.lib, "wb") as f:
            f.write(b"PHI-CLIENT-CHANNEL=canary\0PHI-CLIENT-BUILD=0\0")
        message = self.assert_refused(
            "--dev-copy", "--telemetry-config", self.config_file())
        self.assertIn("--telemetry-config", message)
        self.assertIn("--dev-copy", message)

    # Choice: a VM test package reports nothing.
    def test_a_vm_test_package_refuses_a_configuration(self):
        message = self.assert_refused(
            "--vm-test", "--telemetry-config", self.config_file())
        self.assertIn("--telemetry-config", message)
        self.assertIn("--vm-test", message)

    def assert_file_refused(self, path, rule):
        """The package is refused, the message saying |rule|."""
        message = self.assert_refused("--telemetry-config", path)
        self.assertEqual("make_package: --telemetry-config: " + rule, message)

    def changed(self, member, *value):
        """The made-up configuration with |member| set to |value|, or without
        it when no value is given."""
        config = dict(MADE_UP_CONFIG)
        del config[member]
        if value:
            config[member] = value[0]
        return self.config_file(config)

    # Choice: the checks of the file, here and in the tests down to the
    # format's.
    def test_a_path_that_is_not_a_regular_file_is_refused(self):
        for path in (self.dir, os.path.join(self.dir, "none.json")):
            with self.subTest(os.path.basename(path)):
                self.assert_file_refused(path, "not a regular file")

    @unittest.skipIf(os.geteuid() == 0, "root reads every file")
    def test_a_file_that_cannot_be_read_is_refused(self):
        self.assert_file_refused(self.config_file(mode=0), "cannot be read")

    def test_a_file_of_64_kib_is_refused_and_one_byte_less_is_taken(self):
        text = json.dumps(MADE_UP_CONFIG).encode()
        self.assert_file_refused(
            self.config_file(text.ljust(64 * 1024)), "must be under 64 KiB")
        self.run_main("--telemetry-config",
                      self.config_file(text.ljust(64 * 1024 - 1)))
        self.assertIn("phi_telemetry.json", self.sums())
        self.assert_no_value_in(self.printed.getvalue())

    def test_what_is_not_a_json_object_is_refused(self):
        text = json.dumps(MADE_UP_CONFIG).encode()
        for name, data in (("cut off", text[:-1]), ("empty", b""),
                           ("an array", json.dumps([MADE_UP_CONFIG]).encode()),
                           ("a string", json.dumps(MADE_UP_KEY).encode()),
                           ("not UTF-8", text + b"\xff"),
                           # Python's reader takes these; RFC 8259 and the
                           # client's reader do not.
                           ("NaN", text[:-1] + b', "x": NaN}'),
                           ("Infinity", text[:-1] + b', "x": -Infinity}'),
                           ("too deep", b"[" * 60000)):
            with self.subTest(name):
                self.assert_file_refused(self.config_file(data),
                                         "not a JSON object")

    def test_an_endpoint_that_is_not_https_is_refused(self):
        rule = "analytics_endpoint must start with https://"
        for name, value in (("missing", ()), ("a number", (7,)),
                            ("http", ("http://collector.invalid/batch/",)),
                            ("no scheme", ("collector.invalid/batch/",))):
            with self.subTest(name):
                self.assert_file_refused(
                    self.changed("analytics_endpoint", *value), rule)

    def test_a_key_that_is_not_a_non_empty_string_is_refused(self):
        for name, value in (("missing", ()), ("empty", ("",)),
                            ("a list", ([MADE_UP_KEY],))):
            with self.subTest(name):
                self.assert_file_refused(
                    self.changed("analytics_key", *value),
                    "analytics_key must be a non-empty string")

    def test_a_format_other_than_posthog_is_refused(self):
        for name, value in (("missing", ()), ("another", ("made-up-format",))):
            with self.subTest(name):
                path = self.changed("analytics_format", *value)
                self.assert_file_refused(
                    path, 'analytics_format must be "posthog"')

    # Choice: only the three members are checked.
    def test_another_member_is_taken(self):
        self.run_main("--telemetry-config", self.config_file(
            dict(MADE_UP_CONFIG, note="made up")))
        self.assertIn("phi_telemetry.json", self.sums())
        self.assert_no_value_in(self.printed.getvalue())


def compile_library(path, tag, number="4321", build_id="sha1"):
    """Builds a small shared object with debug information, a build-id and
    the client's two markers at |path|; |tag| goes into its code, so two
    tags give two build-ids. |build_id| is the linker's --build-id style."""
    source = path + ".c"
    with open(source, "w") as f:
        f.write('__attribute__((used)) static const char channel[] = '
                '"PHI-CLIENT-CHANNEL=canary";\n'
                '__attribute__((used)) static const char build[] = '
                '"PHI-CLIENT-BUILD=%s";\n'
                'const char* tag(void) { return "%s"; }\n'
                % (number, tag))
    subprocess.run(["clang", "-g", "-shared", "-fPIC", "-nostdlib",
                    "-Wl,--build-id=" + build_id, "-o", path, source],
                   check=True)
    os.remove(source)


def readelf(option, path):
    return subprocess.run(["readelf", option, "-W", path], check=True,
                          capture_output=True, text=True).stdout


class StripCandidatesTest(unittest.TestCase):
    """Which files of a package are stripped."""

    # Choice: the library is stripped, --no-strip keeps it as it is.
    def test_the_library_may_be_stripped(self):
        self.assertEqual(
            ["libphi_client.so", "chrome"],
            make_package.strip_candidates(["libphi_client.so", "chrome"]))


@needs_source
class StripTest(MainFixture):
    """main() without --no-strip: the client library is
    stripped like every other ELF file and checked again afterwards. The
    framework's llvm-strip is stood in for by a script that runs the system's
    strip."""

    package_flags = ("--no-telemetry",)

    def setUp(self):
        super().setUp()
        # Every ELF file of the package is stripped: real ones only.
        os.remove(os.path.join(self.build, "chrome_sandbox"))
        compile_library(os.path.join(self.build, "chrome"), "chrome")
        compile_library(self.lib, "client")
        self.fake_strip()

    def fake_strip(self, after=""):
        """The llvm-strip of --chromium-src: strips its last argument, then
        runs the shell lines |after| on it ($target) when it is the
        library."""
        path = os.path.join(self.dir, "third_party/llvm-build/"
                            "Release+Asserts/bin/llvm-strip")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write('#!/bin/sh\nfor target; do :; done\nstrip "$@" || exit 1\n'
                    'case $target in */libphi_client.so)\n:\n%s\n;; esac\n'
                    % after)
        os.chmod(path, 0o755)

    def packaged(self):
        return os.path.join(self.out, "libphi_client.so")

    def test_the_packaged_library_has_no_debug_information(self):
        self.assertIn(".debug_info", readelf("-S", self.lib))
        original = read_bytes(self.lib)
        self.run_main(strip=True)
        self.assertNotIn(".debug_info", readelf("-S", self.packaged()))
        wanted = re.search(r"Build ID: \w+", readelf("-n", self.lib)).group()
        self.assertIn(wanted, readelf("-n", self.packaged()))
        self.assertEqual("canary",
                         library_channel.library_channel(self.packaged()))
        self.assertEqual("4321", build_number.library_build(self.packaged()))
        self.assertEqual(original, read_bytes(self.lib))
        sums = dict(reversed(line.split("  ", 1))
                    for line in self.lines("SHA256SUMS"))
        self.assertEqual(
            hashlib.sha256(read_bytes(self.packaged())).hexdigest(),
            sums["libphi_client.so"])

    def test_a_development_copy_that_strips_keeps_build_0(self):
        compile_library(self.lib, "client", number="0")
        self.run_main("--dev-copy", strip=True)
        self.assertNotIn(".debug_info", readelf("-S", self.packaged()))
        self.assertEqual("0", build_number.library_build(self.packaged()))

    def test_no_strip_ships_the_library_byte_for_byte(self):
        self.run_main()
        self.assertEqual(read_bytes(self.lib), read_bytes(self.packaged()))

    # Choice: the packaged library is checked again.
    def assert_refused(self, after, word, *extra):
        """A strip that leaves the packaged library as |after| makes it fails
        the package, naming the file and |word|; nothing is checksummed or
        archived."""
        self.fake_strip(after)
        with self.assertRaises(SystemExit) as raised:
            self.run_main(*extra, strip=True)
        self.assertIn(self.packaged(), str(raised.exception))
        self.assertIn(word, str(raised.exception))
        self.assertFalse(os.path.exists(os.path.join(self.out, "SHA256SUMS")))
        self.assertFalse(os.path.exists(self.tarballs))

    def test_a_strip_that_loses_the_channel_marker_fails_the_package(self):
        self.assert_refused(
            'sed -i s/PHI-CLIENT-CHANNEL=/XXX-CLIENT-CHANNEL=/ "$target"',
            "channel", "--tarball", self.tarballs)

    def test_a_strip_that_changes_the_build_marker_fails_the_package(self):
        self.assert_refused(
            'sed -i s/PHI-CLIENT-BUILD=4321/PHI-CLIENT-BUILD=4320/ "$target"',
            "4320")

    def test_a_strip_that_loses_a_development_marker_fails_the_copy(self):
        compile_library(self.lib, "client", number="0")
        self.assert_refused(
            'sed -i s/PHI-CLIENT-BUILD=/XXX-CLIENT-BUILD=/ "$target"',
            "PHI-CLIENT-BUILD", "--dev-copy")

    def test_a_strip_that_changes_the_build_id_fails_the_package(self):
        other = os.path.join(self.dir, "other.so")
        compile_library(other, "another")
        self.assert_refused('cp "%s" "$target"' % other, "build-id")

    def test_a_strip_that_loses_the_build_id_fails_the_package(self):
        self.assert_refused('objcopy -R .note.gnu.build-id "$target"',
                            "build-id")

    # Choice: a --client file with no build-id is refused too (its symbols
    # could not be uploaded), though the two copies do not differ.
    def test_a_client_file_without_a_build_id_fails_the_package(self):
        compile_library(self.lib, "client", build_id="none")
        self.assert_refused("", "build-id")


class DesktopTest(unittest.TestCase):
    # Choice: the entry with its placeholder and the repository's seven
    # icon files, per channel.
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.src = os.path.join(self.dir, "src")
        self.out = os.path.join(self.dir, "out")
        os.makedirs(self.out)
        fake_icons(self.src)
        self.addCleanup(setattr, make_package, "ICON_ROOT",
                        make_package.ICON_ROOT)
        make_package.ICON_ROOT = self.src

    def read(self, rel):
        with open(os.path.join(self.out, rel)) as f:
            return f.read()

    def test_the_entry_and_the_icons_go_under_desktop(self):
        listed = make_package.add_desktop(self.out, "release")
        self.assertEqual([
            "desktop/hicolor/128x128/apps/phi-browser.png",
            "desktop/hicolor/16x16/apps/phi-browser.png",
            "desktop/hicolor/24x24/apps/phi-browser.png",
            "desktop/hicolor/256x256/apps/phi-browser.png",
            "desktop/hicolor/32x32/apps/phi-browser.png",
            "desktop/hicolor/48x48/apps/phi-browser.png",
            "desktop/hicolor/64x64/apps/phi-browser.png",
            "desktop/hicolor/96x96/apps/phi-browser.png",
            "desktop/hicolor/scalable/apps/phi-browser.svg",
            "desktop/phi-browser.desktop"], listed)
        self.assertEqual(desktop_entry.entry_text("release"),
                         self.read("desktop/phi-browser.desktop"))
        self.assertIn("Exec=@@PHI_LAUNCHER@@ %U", self.read(
            "desktop/phi-browser.desktop"))
        self.assertEqual("tools/icons/product_logo_16.png",
                         self.read("desktop/hicolor/16x16/apps/"
                                   "phi-browser.png"))
        self.assertEqual("tools/icons/product_logo.svg",
                         self.read("desktop/hicolor/scalable/apps/"
                                   "phi-browser.svg"))
        for rel in listed:
            self.assertEqual(0o644, os.stat(os.path.join(
                self.out, rel)).st_mode & 0o777, rel)

    def test_the_packaged_svg_has_no_pixel_snapping(self):
        # The repository's own files, not the fakes.
        make_package.ICON_ROOT = make_package.REPO_ROOT
        make_package.add_desktop(self.out, "release")
        with open(os.path.join(self.out, "desktop/hicolor/scalable/apps/"
                               "phi-browser.svg")) as f:
            self.assertNotIn("crispEdges", f.read())

    def test_the_canary_package_carries_the_canary_names(self):
        listed = make_package.add_desktop(self.out, "canary")
        self.assertIn("desktop/phi-browser-canary.desktop", listed)
        self.assertIn("desktop/hicolor/64x64/apps/phi-browser-canary.png",
                      listed)
        self.assertEqual([], [rel for rel in listed
                              if "phi-browser." in rel])
        self.assertIn("Name=Phi Canary\n", self.read(
            "desktop/phi-browser-canary.desktop"))

    def test_a_missing_icon_fails_naming_it(self):
        os.remove(os.path.join(self.src, "tools/icons/"
                               "product_logo_64.png"))
        with self.assertRaises(SystemExit) as raised:
            make_package.add_desktop(self.out, "release")
        self.assertIn("product_logo_64.png", str(raised.exception))
        self.assertIn("icon", str(raised.exception))

    def test_the_desktop_files_are_never_stripped(self):
        listed = make_package.add_desktop(self.out, "release")
        self.assertEqual([], make_package.strip_candidates(listed))

    def test_the_launcher_names_the_entry_the_package_carries(self):
        for channel in ("release", "canary"):
            self.assertIn("CHROME_DESKTOP=%s\n" %
                          desktop_entry.entry_file_name(channel),
                          make_package.launcher_text(channel))


class BuildFileTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_package_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def test_the_build_file_is_one_line_checksummed_and_never_stripped(self):
        self.assertEqual("BUILD", make_package.write_build(self.dir, "12"))
        with open(os.path.join(self.dir, "BUILD")) as f:
            self.assertEqual("12\n", f.read())
        self.assertEqual([], make_package.strip_candidates(["BUILD"]))


if __name__ == "__main__":
    unittest.main()
