#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of upload_symbols.py. Run: python3 tools/upload_symbols_test.py

The ELF files are small shared objects built here with the system clang (the
compiler build-client.py uses). The `sentry` command is a fake that records
its arguments, environment and working directory: no test runs the real
command or sends anything anywhere.

The command line, environment and empty directory are those of the first
package's upload; a test marked Choice: is this tool's own small choice."""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import make_package  # noqa: E402
import upload_symbols  # noqa: E402

FAKE_SENTRY = """\
#!/usr/bin/env python3
import json, os, sys
here = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(here, "calls.jsonl"), "a") as f:
    f.write(json.dumps({
        "argv": sys.argv[1:],
        "env": {k: v for k, v in os.environ.items()
                if k.startswith("SENTRY")},
        "cwd": os.getcwd(),
        "cwd_entries": os.listdir("."),
    }) + "\\n")
exit_file = os.path.join(here, "exit")
sys.exit(int(open(exit_file).read()) if os.path.exists(exit_file) else 0)
"""

# Made-up values: the Sentry organisation and project come from the
# environment.
PROJECT_ENV = {"SENTRY_ORG": "example-org",
               "SENTRY_PROJECT": "example-project"}

# The ten ELF files the first x64 release package stripped (package.log of
# that package: "274 files, 10 stripped"), by their names in the package.
FIRST_PACKAGE_ELF = (
    "chrome", "chrome_crashpad_handler", "libEGL.so", "libGLESv2.so",
    "libqt5_shim.so", "libqt6_shim.so", "libVkICD_mock_icd.so",
    "libVkLayer_khronos_validation.so", "libvk_swiftshader.so",
    "libvulkan.so.1")


def compile_elf(path, tag, build_id=True, target=None):
    """Builds a small shared object with debug information at |path|; |tag|
    goes into its code, so two tags give two build-ids."""
    source = path + ".c"
    with open(source, "w") as f:
        f.write('const char* tag(void) { return "%s"; }\n' % tag)
    command = ["clang", "-g", "-shared", "-fPIC", "-nostdlib", "-o", path,
               source, "-Wl,--build-id" + ("" if build_id else "=none")]
    if target:
        command.insert(1, "--target=" + target)
    subprocess.run(command, check=True)
    os.remove(source)


def readelf_build_id(path):
    """The build-id as binutils' readelf prints it: the independent source
    the printed lines are checked against."""
    out = subprocess.run(["readelf", "-n", path], check=True,
                         capture_output=True, text=True).stdout
    return re.search(r"Build ID: ([0-9a-f]+)", out).group(1)


class UploadTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cache = tempfile.mkdtemp(prefix="upload_symbols_test.cache.")
        for name in list(make_package.SHIPPED_ELF) + ["libphi_client.so"]:
            compile_elf(os.path.join(cls.cache, name), name)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.cache)

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="upload_symbols_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.build = os.path.join(self.dir, "build")
        os.makedirs(self.build)
        for name in make_package.SHIPPED_ELF:
            if name not in make_package.OPTIONAL_ELF:
                shutil.copy2(os.path.join(self.cache, name), self.build)
        self.client = os.path.join(self.dir, "stamped", "libphi_client.so")
        os.makedirs(os.path.dirname(self.client))
        shutil.copy2(os.path.join(self.cache, "libphi_client.so"),
                     self.client)
        bin_dir = os.path.join(self.dir, "bin")
        os.makedirs(bin_dir)
        self.sentry = os.path.join(bin_dir, "sentry")
        with open(self.sentry, "w") as f:
            f.write(FAKE_SENTRY)
        os.chmod(self.sentry, 0o755)
        self.temp = os.path.join(self.dir, "tmp")
        os.makedirs(self.temp)

    def run_tool(self, *extra, sentry=True, env=None):
        argv = ["--build-dir", self.build, "--client", self.client]
        if sentry:
            argv += ["--sentry", self.sentry]
        if env is None:
            env = PROJECT_ENV
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err), \
                mock.patch.object(tempfile, "tempdir", self.temp), \
                mock.patch.dict(os.environ, env):
            for name in set(PROJECT_ENV) - set(env):
                os.environ.pop(name, None)
            rc = upload_symbols.main(argv + list(extra))
        return rc, out.getvalue(), err.getvalue()

    def calls(self):
        path = os.path.join(self.dir, "bin", "calls.jsonl")
        if not os.path.exists(path):
            return []
        with open(path) as f:
            return [json.loads(line) for line in f]

    def uploaded(self):
        (call,) = self.calls()
        return call["argv"][3:]

    def package(self):
        """A package directory as make_package.py lays it out: stripped
        copies of the build's files, and a copy of the client (left as built
        here; the test of a stripped one strips it)."""
        pkg = os.path.join(self.dir, "pkg")
        os.makedirs(pkg)
        for build_name, name in make_package.SHIPPED_ELF.items():
            source = os.path.join(self.build, build_name)
            if os.path.exists(source):
                shutil.copy2(source, os.path.join(pkg, name))
                subprocess.run(["strip", "--strip-unneeded",
                                os.path.join(pkg, name)], check=True)
        shutil.copy2(self.client, os.path.join(pkg, "libphi_client.so"))
        return pkg

    # -- the files

    def test_every_shipped_elf_file_and_the_client_are_uploaded(self):
        rc, _, err = self.run_tool()
        self.assertEqual(0, rc, err)
        names = [os.path.basename(path) for path in self.uploaded()]
        for name in FIRST_PACKAGE_ELF:
            self.assertIn(name, names)
        self.assertIn("libphi_client.so", names)
        for build_name in make_package.SHIPPED_ELF:
            if build_name not in make_package.OPTIONAL_ELF:
                self.assertIn(build_name, names)
        self.assertEqual(len(FIRST_PACKAGE_ELF) + 1, len(names))

    def test_the_files_are_taken_from_the_build_dir_and_the_client(self):
        self.run_tool()
        paths = self.uploaded()
        self.assertIn(os.path.join(os.path.abspath(self.build), "chrome"),
                      paths)
        self.assertIn(os.path.abspath(self.client), paths)

    # Choice: the sandbox is optional, as make_package.add_sandbox ships it
    # only when the build has it.
    def test_the_sandbox_is_uploaded_when_the_build_has_it(self):
        shutil.copy2(os.path.join(self.cache, "chrome_sandbox"), self.build)
        rc, out, err = self.run_tool()
        self.assertEqual(0, rc, err)
        self.assertIn(os.path.join(os.path.abspath(self.build),
                                   "chrome_sandbox"), self.uploaded())
        self.assertIn("chrome-sandbox ", out)

    # -- the refusals

    def assert_refused(self, rc, err, name):
        self.assertEqual(1, rc)
        self.assertIn(name, err)
        self.assertEqual([], self.calls())

    def test_a_missing_file_is_refused_naming_it(self):
        os.remove(os.path.join(self.build, "libvulkan.so.1"))
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, "libvulkan.so.1")

    def test_a_missing_client_is_refused_naming_it(self):
        os.remove(self.client)
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, self.client)

    def test_a_file_without_a_build_id_is_refused_naming_it(self):
        compile_elf(os.path.join(self.build, "libEGL.so"), "x",
                    build_id=False)
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, "libEGL.so")
        self.assertIn("build-id", err)

    def test_a_stripped_file_is_refused_naming_it(self):
        subprocess.run(["strip", "--strip-unneeded",
                        os.path.join(self.build, "chrome")], check=True)
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, "chrome")
        self.assertIn("debug information", err)

    # Choice: a file that is not ELF is refused too.
    def test_a_file_that_is_not_elf_is_refused_naming_it(self):
        with open(os.path.join(self.build, "libGLESv2.so"), "w") as f:
            f.write("text")
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, "libGLESv2.so")

    # Choice: a cut-short header is refused, not a traceback.
    def test_a_cut_short_elf64_header_is_refused_naming_it(self):
        with open(os.path.join(self.build, "libEGL.so"), "wb") as f:
            f.write(b"\x7fELF\x02\x01\x01" + b"\0" * 11 + b"\x3e\0" +
                    b"\0" * 40)
        rc, _, err = self.run_tool()
        self.assert_refused(rc, err, "libEGL.so")

    def test_a_package_made_from_this_build_is_accepted(self):
        pkg = self.package()
        rc, _, err = self.run_tool("--package", pkg)
        self.assertEqual(0, rc, err)

    # Choice: the packaged client library is stripped; the unstripped one
    # stays with --client.
    def test_a_stripped_packaged_client_is_accepted(self):
        pkg = self.package()
        packaged = os.path.join(pkg, "libphi_client.so")
        subprocess.run(["strip", "--strip-unneeded", packaged], check=True)
        self.assertFalse(upload_symbols.read_elf(packaged)[2])
        rc, _, err = self.run_tool("--package", pkg)
        self.assertEqual(0, rc, err)
        self.assertIn(os.path.abspath(self.client), self.uploaded())

    def test_a_packaged_file_with_another_build_id_is_refused(self):
        pkg = self.package()
        compile_elf(os.path.join(pkg, "libqt6_shim.so"), "another build")
        rc, _, err = self.run_tool("--package", pkg)
        self.assert_refused(rc, err, "libqt6_shim.so")

    def test_a_packaged_client_with_another_build_id_is_refused(self):
        pkg = self.package()
        compile_elf(os.path.join(pkg, "libphi_client.so"), "another")
        rc, _, err = self.run_tool("--package", pkg)
        self.assert_refused(rc, err, "libphi_client.so")

    def test_a_package_without_a_shipped_file_is_refused(self):
        pkg = self.package()
        os.remove(os.path.join(pkg, "chrome_crashpad_handler"))
        rc, _, err = self.run_tool("--package", pkg)
        self.assert_refused(rc, err, "chrome_crashpad_handler")

    # Choice: a VM test package's symbols are never uploaded.
    def test_a_vm_test_package_is_refused(self):
        pkg = self.package()
        with open(os.path.join(pkg, "VM_TEST"), "w") as f:
            f.write("This is a VM test build, not a release.\n")
        rc, _, err = self.run_tool("--package", pkg)
        self.assert_refused(rc, err, "VM_TEST")
        self.assertIn(pkg, err)

    # -- the printed lines and the record

    def test_one_line_per_file_names_it_its_machine_and_build_id(self):
        rc, out, _ = self.run_tool()
        self.assertEqual(0, rc)
        lines = out.splitlines()
        self.assertIn("chrome x86_64 " + readelf_build_id(
            os.path.join(self.build, "chrome")), lines)
        self.assertIn("libphi_client.so x86_64 " + readelf_build_id(
            self.client), lines)
        self.assertEqual(len(FIRST_PACKAGE_ELF) + 1, len(
            [line for line in lines if " x86_64 " in line]))

    def test_an_arm64_file_is_named_aarch64(self):
        compile_elf(self.client, "arm", target="aarch64-linux-gnu")
        rc, out, err = self.run_tool()
        self.assertEqual(0, rc, err)
        self.assertIn("libphi_client.so aarch64 " + readelf_build_id(
            self.client), out.splitlines())

    def test_the_record_holds_the_printed_lines(self):
        record = os.path.join(self.dir, "symbols.txt")
        rc, out, _ = self.run_tool("--record", record)
        self.assertEqual(0, rc)
        with open(record) as f:
            written = f.read().splitlines()
        self.assertEqual(len(FIRST_PACKAGE_ELF) + 1, len(written))
        for line in written:
            self.assertIn(line, out.splitlines())

    # Choice: the record is of an upload made (none for a preview or a
    # failed command).
    def test_a_preview_writes_no_record(self):
        record = os.path.join(self.dir, "symbols.txt")
        rc, _, _ = self.run_tool("--preview", "--record", record)
        self.assertEqual(0, rc)
        self.assertFalse(os.path.exists(record))

    def test_no_record_is_written_when_the_command_fails(self):
        with open(os.path.join(self.dir, "bin", "exit"), "w") as f:
            f.write("3")
        record = os.path.join(self.dir, "symbols.txt")
        rc, _, _ = self.run_tool("--record", record)
        self.assertEqual(3, rc)
        self.assertFalse(os.path.exists(record))

    # -- the command

    def test_the_command_uploads_and_waits_with_the_project_environment(self):
        self.run_tool()
        (call,) = self.calls()
        self.assertEqual(["debug-files", "upload", "--wait"], call["argv"][:3])
        self.assertEqual(3 + len(FIRST_PACKAGE_ELF) + 1, len(call["argv"]))
        self.assertEqual("example-org", call["env"]["SENTRY_ORG"])
        self.assertEqual("example-project", call["env"]["SENTRY_PROJECT"])
        self.assertEqual("1", call["env"]["SENTRY_CLI_NO_TELEMETRY"])

    def test_it_runs_in_a_new_empty_directory_removed_afterwards(self):
        self.run_tool()
        (call,) = self.calls()
        self.assertEqual([], call["cwd_entries"])
        self.assertNotEqual(os.getcwd(), call["cwd"])
        self.assertTrue(call["cwd"].startswith(self.temp), call["cwd"])
        self.assertFalse(os.path.exists(call["cwd"]))

    def test_the_exit_code_is_the_commands(self):
        with open(os.path.join(self.dir, "bin", "exit"), "w") as f:
            f.write("7")
        rc, _, _ = self.run_tool()
        self.assertEqual(7, rc)

    def test_preview_passes_no_upload_and_does_not_wait(self):
        self.run_tool("--preview")
        (call,) = self.calls()
        self.assertEqual(["debug-files", "upload", "--no-upload"],
                         call["argv"][:3])
        self.assertNotIn("--wait", call["argv"])

    def test_the_sentry_command_is_found_on_path_by_default(self):
        with mock.patch.dict(os.environ, {
                "PATH": os.path.dirname(self.sentry) + os.pathsep +
                os.environ["PATH"]}):
            rc, _, err = self.run_tool(sentry=False)
        self.assertEqual(0, rc, err)
        self.assertEqual(1, len(self.calls()))

    def test_a_missing_organisation_or_project_is_refused_naming_it(self):
        for name in PROJECT_ENV:
            for env in ({k: v for k, v in PROJECT_ENV.items() if k != name},
                        dict(PROJECT_ENV, **{name: ""})):
                with self.subTest(name=name, env=env):
                    rc, out, err = self.run_tool(env=env)
                    self.assert_refused(rc, err, "set " + name)
                    self.assertEqual("", out)

    def test_no_sentry_command_is_refused(self):
        rc, _, err = self.run_tool("--sentry",
                                   os.path.join(self.dir, "no-such"),
                                   sentry=False)
        self.assert_refused(rc, err, "no-such")

    # -- no sources, ever

    def test_sources_cannot_be_asked_for(self):
        for flag in ("--include-sources", "--include-source", "--sources"):
            with self.assertRaises(SystemExit) as raised, \
                    contextlib.redirect_stderr(io.StringIO()):
                upload_symbols.main(["--build-dir", self.build, "--client",
                                     self.client, "--sentry", self.sentry,
                                     flag])
            self.assertEqual(2, raised.exception.code)
        self.assertEqual([], self.calls())

    def test_the_argument_list_never_carries_a_source_option(self):
        self.run_tool()
        self.run_tool("--preview")
        for call in self.calls():
            options = [arg for arg in call["argv"] if arg.startswith("-")]
            self.assertIn(options, (["--wait"], ["--no-upload"]))


if __name__ == "__main__":
    unittest.main()
