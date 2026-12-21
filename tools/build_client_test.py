#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of build-client.py. Run: python3 tools/build_client_test.py

They drive the script's build steps with the host clang++ on small sources in
temporary directories; none needs the framework's checkout.
"""

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
import signal
import shutil
import subprocess
import sys
import tempfile
import time
import types
import unittest
import unittest.mock

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_build_client():
    sys.dont_write_bytecode = True  # No __pycache__ beside the script.
    spec = importlib.util.spec_from_file_location(
        "build_client", os.path.join(REPO_DIR, "build-client.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


build_client = load_build_client()
sys.path.insert(0, os.path.join(REPO_DIR, "tools"))
import build_number  # noqa: E402
import core_build  # noqa: E402
import framework_base  # noqa: E402
import framework_version  # noqa: E402
import library_channel  # noqa: E402
CLANG = shutil.which("clang++")


class TempDirTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="build_client_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, text):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        return path


class CompileTest(TempDirTest):
    def compile(self, sources, flags):
        return build_client.compile_all(build_client.compile_jobs(
            CLANG, [], [], flags, sources, os.path.join(self.dir, "obj")))

    @staticmethod
    def read(path):
        with open(path, "rb") as f:
            return f.read()

    def test_the_markers_survive_the_librarys_section_gc(self):
        # The channel and build markers are referenced by nothing; a
        # library compiled and linked with the library's flags
        # (-fdata-sections, --gc-sections) must still carry both, or the
        # build's and make_package.py's marker checks fail.
        objs = build_client.compile_all(build_client.compile_jobs(
            CLANG, [], [REPO_DIR], [],
            [os.path.join(REPO_DIR, "client", "channel.cc"),
             os.path.join(REPO_DIR, "client", "build_marker.cc")],
            os.path.join(self.dir, "obj")))
        library = os.path.join(self.dir, "libmarkers.so")
        subprocess.run([CLANG, "-shared", "-o", library] + objs +
                       build_client.LINK_FLAGS, check=True)
        self.assertEqual("canary", library_channel.library_channel(library))
        self.assertEqual("0", build_number.library_build(library))

    def test_an_open_source_library_carries_its_marker(self):
        objs = build_client.compile_all(build_client.compile_jobs(
            CLANG, [], [REPO_DIR], ["-D" + build_client.OSS_DEFINE],
            [os.path.join(REPO_DIR, "client", "channel.cc")],
            os.path.join(self.dir, "obj")))
        library = os.path.join(self.dir, "libmarker.so")
        subprocess.run([CLANG, "-shared", "-o", library] + objs +
                       build_client.LINK_FLAGS, check=True)
        self.assertEqual("opensource",
                         library_channel.library_channel(library))

    def test_changed_flag_recompiles_every_object(self):
        sources = [self.write("a.cc", "int a = VALUE;\n"),
                   self.write("b.cc", "int b = VALUE;\n")]
        objs = self.compile(sources, ["-DVALUE=1"])
        before = [self.read(obj) for obj in objs]

        self.assertEqual(objs, self.compile(sources, ["-DVALUE=2"]))

        for obj, old in zip(objs, before):
            self.assertTrue(old != self.read(obj), obj + " was not rebuilt")

    def test_changed_system_header_recompiles_the_object(self):
        # The framework's ABI headers come in through -isystem; a change to
        # one of them (a shell ABI bump) must rebuild what includes it.
        header = self.write("sys/abi.h", "#define ABI 1\n")
        source = self.write("a.cc", "#include <abi.h>\nint a = ABI;\n")
        flags = ["-isystem", os.path.dirname(header)]
        obj, = self.compile([source], flags)
        before = self.read(obj)
        with open(header, "w") as f:
            f.write("#define ABI 2\n")
        future = os.stat(obj).st_mtime + 5
        os.utime(header, (future, future))

        self.compile([source], flags)

        self.assertTrue(before != self.read(obj),
                        "the object was not rebuilt")

    def test_unchanged_build_leaves_objects_alone(self):
        sources = [self.write("a.cc", "int a = 1;\n")]
        obj, = self.compile(sources, [])
        built = os.stat(obj).st_mtime_ns

        self.compile(sources, [])

        self.assertEqual(built, os.stat(obj).st_mtime_ns)


class LockTest(TempDirTest):
    """A lock naming a small git repository standing in for the framework."""

    def setUp(self):
        super().setUp()
        self.framework = os.path.join(self.dir, "framework")
        api = "framework/chrome/browser/phinomenon/phi_framework/"
        self.write(api + "phi_framework_api.h",
                   "inline constexpr uint32_t kPhiFrameworkAbiVersion = 10;\n")
        self.write(api + "phi_linux_shell_api.h",
                   "inline constexpr uint32_t kPhiLinuxShellAbiVersion = 2;\n")
        self.git("init", "-q")
        self.first = self.commit("first")
        self.second = self.commit("second")

    def git(self, *args):
        return subprocess.run(
            ["git", "-C", self.framework, "-c", "user.name=test",
             "-c", "user.email=test@example.com"] + list(args),
            check=True, capture_output=True, text=True).stdout.strip()

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", message)
        return self.git("rev-parse", "HEAD")

    def read_lock(self, commit, abi_version=10, shell_abi_version=2,
                  **kwargs):
        lock = {"kind": "local-checkout", "chromium_src": self.framework,
                "abi_version": abi_version}
        if shell_abi_version is not None:
            lock["linux_shell_abi_version"] = shell_abi_version
        if commit:
            lock["commit"] = commit
        path = os.path.join(self.dir, "framework.lock")
        framework_base.write_lock_pair(path, lock)
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            src, self.head = build_client.read_lock(path, **kwargs)
        return src, stderr.getvalue()

    def test_framework_at_the_locked_commit_builds_quietly(self):
        self.assertEqual((self.framework, ""), self.read_lock(self.second))

    def test_framework_ahead_of_the_lock_builds_with_a_warning(self):
        src, warning = self.read_lock(self.first)
        self.assertEqual(self.framework, src)
        self.assertIn(self.first, warning)
        self.assertIn(self.second, warning)

    def test_the_lock_check_hands_back_the_framework_head(self):
        # The head it read is the commit the library is built against.
        self.read_lock(self.second)
        self.assertEqual(self.second, self.head)
        self.read_lock(self.first)
        self.assertEqual(self.second, self.head)

    def test_framework_ahead_of_the_lock_fails_a_strict_build(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.first, strict=True)
        self.assertIn(self.first, str(raised.exception))
        self.assertIn(self.second, str(raised.exception))

    def test_framework_without_the_locked_commit_in_its_history_fails(self):
        self.git("checkout", "-q", self.first)
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second)
        self.assertIn(self.first, str(raised.exception))
        self.assertIn(self.second, str(raised.exception))

    def test_abi_version_the_header_disagrees_with_fails(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second, abi_version=11)
        self.assertIn("kPhiFrameworkAbiVersion", str(raised.exception))

    def test_shell_abi_version_the_header_disagrees_with_fails(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second, shell_abi_version=1)
        self.assertIn("kPhiLinuxShellAbiVersion", str(raised.exception))

    def test_lock_without_a_shell_abi_version_fails(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second, shell_abi_version=None)
        self.assertIn("linux_shell_abi_version", str(raised.exception))

    def test_framework_without_the_shell_header_fails(self):
        os.remove(os.path.join(self.framework, "chrome/browser/phinomenon/"
                               "phi_framework/phi_linux_shell_api.h"))
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second)
        self.assertIn("phi_linux_shell_api.h", str(raised.exception))

    def test_abbreviated_commit_in_the_lock_fails(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(self.second[:12])
        self.assertIn("full", str(raised.exception))

    def test_lock_without_a_commit_fails(self):
        with self.assertRaises(SystemExit) as raised:
            self.read_lock(None)
        self.assertIn("commit", str(raised.exception))


class ScriptHeaderTest(unittest.TestCase):
    def test_the_script_keeps_its_shebang_and_license_header(self):
        # A C++ formatter run on it once rewrote both (found in review).
        with open(os.path.join(REPO_DIR, "build-client.py")) as f:
            first, second, third = f.readline(), f.readline(), f.readline()
        self.assertEqual("#!/usr/bin/env python3\n", first)
        self.assertEqual("# Copyright 2026 Phinomenon Inc.\n", second)
        self.assertEqual(
            "# Licensed under the Apache License, Version 2.0; see the LICENSE"
            " file.\n", third)


class CompileDatabaseTest(TempDirTest):
    """The editor's database, planned for a stand-in for this repository
    against a stand-in for the framework."""

    def setUp(self):
        super().setUp()
        self.framework = os.path.join(self.dir, "framework")
        self.repo = os.path.join(self.dir, "repo")
        for path in ("client/phi_client_main.cc", "client/phi_coordinator.cc",
                     "client/test/coordinator_unittest.cc"):
            self.write("repo/" + path, "")

    def plan(self, arch, out, **kwargs):
        return build_client.plan_build(
            build_client.checkout_framework(self.framework), arch, out,
            repo=self.repo, **kwargs)

    def database(self, arch):
        return build_client.compile_database(
            self.plan(arch, os.path.join(self.dir, "out")))

    def arguments(self, arch, path):
        found = [entry["arguments"] for entry in self.database(arch)
                 if entry["file"] == os.path.join(self.repo, path)]
        self.assertEqual(1, len(found), path)
        return found[0]

    def test_a_release_build_defines_the_channel_and_builds_apart(self):
        canary = self.plan("x64", None)
        release = self.plan("x64", None, channel="release")
        define = "-D" + build_client.RELEASE_DEFINE
        for plan in (release.library, release.test):
            self.assertTrue(plan.out.endswith("-release"), plan.out)
            for _, _, command in plan.jobs:
                self.assertIn(define, command)
        for plan in (canary.library, canary.test):
            self.assertFalse(plan.out.endswith("-release"), plan.out)
            for _, _, command in plan.jobs:
                self.assertNotIn(define, command)

    def test_an_open_source_build_defines_its_switch_and_builds_apart(self):
        # Against the checkout the default is canary: open source is apart.
        oss = self.plan("x64", None, channel="opensource")
        define = "-D" + build_client.OSS_DEFINE
        for plan in (oss.library, oss.test):
            self.assertTrue(plan.out.endswith("x64-opensource"), plan.out)
            for _, _, command in plan.jobs:
                self.assertIn(define, command)
                self.assertNotIn("-D" + build_client.RELEASE_DEFINE, command)
        canary = self.plan("x64", None)
        for plan in (canary.library, canary.test):
            for _, _, command in plan.jobs:
                self.assertNotIn(define, command)

    def test_the_default_channel_of_a_mode_builds_in_out_arch(self):
        # Against a kit the default is open source, in out/<arch>; canary
        # then builds apart; release is apart whatever the default.
        oss = self.plan("x64", None, channel="opensource",
                        default_channel="opensource")
        canary = self.plan("x64", None, channel="canary",
                           default_channel="opensource")
        release = self.plan("x64", None, channel="release",
                            default_channel="opensource")
        self.assertEqual(os.path.join(self.repo, "out", "x64"),
                         oss.library.out)
        self.assertTrue(canary.library.out.endswith("x64-canary"),
                        canary.library.out)
        self.assertTrue(release.library.out.endswith("x64-release"),
                        release.library.out)

    def test_the_default_channel_follows_the_framework(self):
        # The public tree builds against a kit and must not sign in;
        # a build against a checkout of the framework's source keeps canary.
        self.assertEqual("opensource", build_client.default_channel("kit"))
        self.assertEqual("canary", build_client.default_channel("checkout"))

    def test_a_stamped_library_defines_the_number_and_builds_apart(self):
        plain = self.plan("x64", None)
        stamped = self.plan("x64", None, stamp="1234")
        define = "-D" + build_number.DEFINE + "=1234"
        self.assertTrue(stamped.library.out.endswith("-stamped"),
                        stamped.library.out)
        self.assertNotEqual(plain.library.out, stamped.library.out)
        for _, _, command in stamped.library.jobs:
            self.assertIn(define, command)
        # The unit tests and the default library never carry a number.
        for plan in (plain.library, plain.test, stamped.test):
            self.assertFalse(plan.out.endswith("-stamped"), plan.out)
            for _, _, command in plan.jobs:
                self.assertFalse(
                    [a for a in command
                     if a.startswith("-D" + build_number.DEFINE)], command)

    def test_a_stamped_release_library_keeps_both_suffixes(self):
        stamped = self.plan("x64", None, channel="release", stamp="7")
        self.assertTrue(stamped.library.out.endswith("-release-stamped"),
                        stamped.library.out)

    def test_the_forbidden_strings_are_found_in_a_binary(self):
        path = os.path.join(self.dir, "lib.so")
        with open(path, "wb") as f:
            f.write(b"\0abc--skip-onb\0xyz")
        self.assertEqual(["skip-onb"],
                         build_client.forbidden_strings(path))
        with open(path, "wb") as f:
            f.write(b"\0nothing here\0")
        self.assertEqual([], build_client.forbidden_strings(path))

    def test_lists_library_and_test_sources_together(self):
        files = [entry["file"]
                 for entry in self.database(build_client.host_arch())]
        for path in ("client/phi_client_main.cc", "client/phi_coordinator.cc",
                     "client/test/coordinator_unittest.cc"):
            self.assertIn(os.path.join(self.repo, path), files)
        self.assertEqual(sorted(set(files)), sorted(files))

    # Unit tests in the optional directory .claude/, when it is present.
    LOCAL_TESTS = ".claude/tests/client"

    def test_optional_unit_tests_build_like_those_of_the_same_name(self):
        for directory in ("client/test", self.LOCAL_TESTS):
            self.write("repo/%s/data_core_x_unittest.cc" % directory, "")
            self.write("repo/%s/plain_unittest.cc" % directory, "")
        self.write("repo/client/store/data_core/core_abi.cc", "")
        plan = self.plan("x64", None, datacore=self.datacore())
        jobs = {source: (obj, command)
                for source, obj, command in plan.test.jobs}
        files = [entry["file"] for entry in build_client.compile_database(plan)]
        for name in ("data_core_x_unittest.cc", "plain_unittest.cc"):
            public = os.path.join(self.repo, "client/test", name)
            local = os.path.join(self.repo, self.LOCAL_TESTS, name)
            self.assertIn(local, jobs)
            self.assertIn(local, files)  # So clang-tidy reads it too.
            # Its own object, and otherwise the same command.
            self.assertNotEqual(jobs[public][0], jobs[local][0])
            self.assertEqual(
                [a for a in jobs[public][1]
                 if a not in (public, jobs[public][0])],
                [a for a in jobs[local][1]
                 if a not in (local, jobs[local][0])])
        for _, _, command in plan.library.jobs:
            self.assertNotIn(".claude", " ".join(command))

    def test_without_optional_unit_tests_nothing_names_their_directory(self):
        self.write("repo/client/store/data_core/core_abi.cc", "")
        plan = self.plan("x64", None, datacore=self.datacore())
        self.assertEqual(
            [os.path.join(self.repo, "client/test/coordinator_unittest.cc")],
            build_client.test_sources(self.repo))
        for entry in build_client.compile_database(plan):
            self.assertNotIn(".claude", " ".join(entry["arguments"]))

    def test_resources_are_generated_when_there_is_a_page_to_embed(self):
        resources = os.path.join(self.dir, "out/gen/resources.cc")
        files = [entry["file"]
                 for entry in self.database(build_client.host_arch())]
        self.assertNotIn(resources, files)
        self.write("repo/ui/src/main.ts", "")
        files = [entry["file"]
                 for entry in self.database(build_client.host_arch())]
        self.assertIn(resources, files)

    def test_the_unit_tests_get_the_resources_too(self):
        self.write("repo/client/test/page/index.html", "")
        plan = self.plan("x64", None)
        self.assertIn(os.path.join(plan.test.out, "gen-test", "resources.cc"),
                      [source for source, _, _ in plan.test.jobs])

    def test_the_text_catalog_is_compiled_into_the_library_and_the_tests(self):
        plan = self.plan("x64", None)
        library = os.path.join(plan.library.out, "gen", "i18n_catalog.cc")
        test = os.path.join(plan.test.out, "gen-test", "i18n_catalog.cc")
        self.assertEqual(library, plan.library.catalog)
        self.assertEqual(test, plan.test.catalog)
        self.assertIn(library, [s for s, _, _ in plan.library.jobs])
        self.assertIn(test, [s for s, _, _ in plan.test.jobs])
        # Generated files are not this repository's code: no clang-tidy.
        self.assertTrue({library, test} <=
                        set(build_client.generated_sources(plan)))

    def test_no_client_sources_compile_no_text_catalog(self):
        os.remove(os.path.join(self.repo, "client", "phi_client_main.cc"))
        os.remove(os.path.join(self.repo, "client", "phi_coordinator.cc"))
        plan = self.plan("x64", os.path.join(self.dir, "out"))
        self.assertNotIn(plan.library.catalog,
                         [s for s, _, _ in plan.library.jobs])
        self.assertNotIn(plan.test.catalog,
                         [s for s, _, _ in plan.test.jobs])
        # Nor is one generated (there is no i18n/ here to generate it from).
        build_client.embed_catalog(plan.test)
        self.assertFalse(os.path.exists(plan.test.catalog))

    def test_the_text_catalog_is_generated_from_the_repository_i18n(self):
        self.write("repo/i18n/en/client.json", '{"a.key": "First"}')
        self.write("repo/i18n/notes/client.json", '{"a.key": "a note"}')
        plan = self.plan("x64", os.path.join(self.dir, "out"))
        build_client.embed_catalog(plan.test)
        with open(plan.test.catalog) as f:
            self.assertIn('{"a.key", "First"}', f.read())
        # A changed text reaches the generated file (and so the build).
        self.write("repo/i18n/en/client.json", '{"a.key": "Second"}')
        build_client.embed_catalog(plan.test)
        with open(plan.test.catalog) as f:
            self.assertIn('{"a.key", "Second"}', f.read())

    def test_the_page_is_the_built_one(self):
        self.write("repo/ui/src/main.ts", "")
        self.assertEqual(os.path.join(self.repo, "ui", "dist"),
                         build_client.page_dir(self.repo))

    def test_the_unit_tests_always_embed_their_own_test_page(self):
        self.write("repo/client/test/page/index.html", "")
        self.write("repo/ui/src/main.ts", "")
        plan = self.plan("x64", None)
        test_page = os.path.join(self.repo, "client", "test", "page")
        self.assertEqual(test_page, plan.test.page)
        self.assertEqual(os.path.join(self.repo, "ui", "dist"),
                         plan.library.page)
        self.assertIn(os.path.join(plan.test.out, "gen-test", "resources.cc"),
                      [source for source, _, _ in plan.test.jobs])

    def test_no_page_at_all_embeds_nothing(self):
        self.assertIsNone(build_client.page_dir(self.repo))

    def test_the_load_test_host_is_in_the_database(self):
        self.write("repo/client/load_test/host.cc", "")
        files = [entry["file"]
                 for entry in self.database(build_client.host_arch())]
        self.assertIn(os.path.join(self.repo, "client/load_test/host.cc"),
                      files)

    def test_every_client_source_is_also_in_the_unit_tests(self):
        plan = self.plan("x64", None)
        self.assertEqual(
            [os.path.join(self.repo, path)
             for path in ("client/phi_client_main.cc",
                          "client/phi_coordinator.cc",
                          "client/test/coordinator_unittest.cc")] +
            [plan.test.catalog],
            [source for source, _, _ in plan.test.jobs])

    def test_the_clients_own_code_has_no_exceptions_and_no_rtti(self):
        plan = self.plan("x64", None)
        for _, _, cmd in (plan.library.jobs + plan.test.jobs
                          + plan.test.gtest_jobs + plan.test.host_jobs):
            self.assertIn("-fno-exceptions", cmd)
            self.assertIn("-fno-rtti", cmd)

    def test_googletest_is_told_there_is_no_rtti(self):
        plan = self.plan("x64", None)
        for _, _, cmd in plan.test.jobs + plan.test.gtest_jobs:
            self.assertIn("-DGTEST_HAS_RTTI=0", cmd)

    def test_client_sources_see_only_the_frameworks_abi_directory(self):
        args = self.arguments("x64", "client/phi_client_main.cc")
        shim = os.path.join(self.dir, "out", "framework-include")
        self.assertEqual(["-isystem", shim],
                         args[args.index(shim) - 1:args.index(shim) + 1])
        self.assertNotIn("-I" + self.framework, args)
        link = os.path.join(shim, "chrome/browser/phinomenon/phi_framework")
        self.assertEqual(
            os.path.join(self.framework,
                         "chrome/browser/phinomenon/phi_framework"),
            os.readlink(link))

    def test_root_sources_can_include_the_cores_base_headers(self):
        self.write("repo/client/session_restore/restore_record.cc", "")
        compat = os.path.join(self.repo, "phi-client-core", "core", "client",
                              "compat")
        core_dir = os.path.join(self.repo, "phi-client-core")
        plan = self.plan("x64", None)
        commands = {source: cmd for source, _, cmd in plan.library.jobs}
        database = {entry["file"]: entry["arguments"]
                    for entry in build_client.compile_database(plan)}
        for name in ("client/phi_client_main.cc",
                     "client/session_restore/restore_record.cc"):
            source = os.path.join(self.repo, name)
            args = commands[source]
            self.assertEqual(["-isystem", compat],
                             args[args.index(compat) - 1:
                                  args.index(compat) + 1])
            self.assertIn("-D__fastfail(x)=__builtin_trap()", args)
            # "client/x.h" keeps meaning this repository's file: neither the
            # core's roots nor the framework's is on the path.
            for root in (os.path.join(core_dir, "core"), core_dir,
                         self.framework):
                self.assertNotIn(root, args)
                self.assertNotIn("-I" + root, args)
            self.assertEqual(args, database[source])

    def test_the_unit_tests_can_include_the_cores_span_header(self):
        for _, _, cmd in self.plan("x64", None).test.jobs:
            self.assertIn("-D__fastfail(x)=__builtin_trap()", cmd)

    def test_a_given_core_adds_its_compilations_to_the_library_plan(self):
        core = core_build.load_core(REPO_DIR)
        plan = build_client.plan_build(
            build_client.checkout_framework(self.framework), "x64", None,
            repo=self.repo, core=core)
        sources, _ = core.core_sources()
        self.assertEqual(len(sources) + len(core.port_sources()),
                         len(plan.library.core_jobs))
        self.assertTrue(plan.library.vendor_jobs)
        self.assertTrue(plan.test.core_links)
        self.assertEqual(
            [], [e for e in build_client.compile_database(plan)
                 if "phi-client-core" in e["file"]])

    def test_the_framework_values_reach_the_version_unit_only(self):
        # A framework that moves recompiles client/phi_version.cc and
        # nothing else.
        self.write("repo/" + framework_version.SOURCE, "")
        flags = ['-DPHI_CLIENT_CHROMIUM_VERSION="1.2.3.4"',
                 '-DPHI_CLIENT_FRAMEWORK_COMMIT="0123456789ab"']
        plan = self.plan("x64", None, framework_flags=flags)
        unit = os.path.join(self.repo, framework_version.SOURCE)
        for jobs in (plan.library.jobs, plan.test.jobs):
            commands = {source: command for source, _, command in jobs}
            self.assertIn(unit, commands)
            for source, command in commands.items():
                for flag in flags:
                    if source == unit:
                        self.assertIn(flag, command)
                    else:
                        self.assertNotIn(flag, command, source)

    def test_the_session_restore_module_is_a_library_and_test_source(self):
        self.write("repo/client/session_restore/restore_record.cc", "")
        source = os.path.join(self.repo,
                              "client/session_restore/restore_record.cc")
        plan = self.plan("x64", None)
        self.assertIn(source, [job[0] for job in plan.library.jobs])
        self.assertIn(source, [job[0] for job in plan.test.jobs])

    def datacore(self):
        """A stand-in data core lock: its source and vendored SQLite."""
        source = os.path.join(self.dir, "dc")
        self.write("dc/include/phi_core.h", "")
        self.write("vendor/libsqlite3-sys/sqlite3/sqlite3.h",
                   '#define SQLITE_VERSION        "3.1.2"\n')
        return {"source": source, "vendor": os.path.join(self.dir, "vendor"),
                "abi": "1.64"}

    def commands(self, jobs):
        return {source: command for source, _, command in jobs}

    def test_the_library_link_keeps_the_whole_data_core_interface(self):
        # --gc-sections would drop the interface functions the client
        # does not call; each one is a root of the library's link, so the
        # library still holds all of them (check_data_core_linked).
        lock = self.datacore()
        self.write("dc/include/phi_core.h",
                   "/* phi_core_comment_v1(void); */\n"
                   "uint32_t phi_core_abi_version(void);\n"
                   "void phi_core_merge_v1(const uint8_t* in, size_t n);\n")
        self.assertEqual(["-Wl,--undefined=phi_core_abi_version",
                          "-Wl,--undefined=phi_core_merge_v1"],
                         build_client.data_core_link_roots(lock))

    def test_the_data_core_module_is_a_library_and_test_source(self):
        self.write("repo/client/store/data_core/core_abi.cc", "")
        source = os.path.join(self.repo, "client/store/data_core/core_abi.cc")
        plan = self.plan("x64", None)
        self.assertIn(source, [job[0] for job in plan.library.jobs])
        self.assertIn(source, [job[0] for job in plan.test.jobs])

    def test_only_the_data_core_sources_see_its_header(self):
        self.write("repo/client/store/data_core/core_abi.cc", "")
        self.write("repo/client/test/data_core_unittest.cc", "")
        include = ["-isystem", os.path.join(self.dir, "dc", "include")]
        plan = self.plan("x64", None, datacore=self.datacore())
        for mode in (plan.library, plan.test):
            for source, command in self.commands(mode.jobs).items():
                sees = ("/data_core/" in source or
                        os.path.basename(source).startswith("data_core_"))
                joined = " ".join(command)
                self.assertEqual(sees, " ".join(include) in joined, source)

    def test_only_the_data_core_tests_get_the_locked_versions(self):
        self.write("repo/client/store/data_core/core_abi.cc", "")
        self.write("repo/client/test/data_core_unittest.cc", "")
        plan = self.plan("x64", None, datacore=self.datacore())
        defines = ["-DPHI_DATACORE_ABI_MAJOR=1", "-DPHI_DATACORE_ABI_MINOR=64",
                   '-DPHI_DATACORE_SQLITE_VERSION="3.1.2"']
        test = os.path.join(self.repo, "client/test/data_core_unittest.cc")
        for source, command in self.commands(plan.test.jobs).items():
            for define in defines:
                if source == test:
                    self.assertIn(define, command)
                else:
                    self.assertNotIn(define, command, source)
        for command in self.commands(plan.library.jobs).values():
            self.assertNotIn(defines[0], command)

    def test_without_a_data_core_lock_no_source_gets_its_flags(self):
        self.write("repo/client/store/data_core/core_abi.cc", "")
        plan = self.plan("x64", None)
        for mode in (plan.library, plan.test):
            for command in self.commands(mode.jobs).values():
                self.assertNotIn("PHI_DATACORE", " ".join(command))
                self.assertNotIn(os.path.join(self.dir, "dc"),
                                 " ".join(command))

    def codec_tree(self):
        self.write("repo/datacore/codec/wire.cc", "")
        self.write("repo/client/test/datacore_codec_unittest.cc", "")
        return os.path.join(self.repo, "datacore/codec/wire.cc")

    def test_the_codec_is_built_into_the_library_and_the_tests(self):
        wire = self.codec_tree()
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out)
        gen = os.path.join(out, "gen-datacore")
        generated = os.path.join(gen, "datacore/codec/host_v1.cc")
        corpus = os.path.join(gen, "datacore/codec/host_v1_corpus.cc")
        self.assertEqual([wire, generated],
                         [job[0] for job in plan.library.datacore_jobs])
        self.assertEqual([wire, generated, corpus],
                         [job[0] for job in plan.test.datacore_jobs])
        # Apart from the client's own sources.
        for mode in (plan.library, plan.test):
            self.assertNotIn(wire, [job[0] for job in mode.jobs])

    def test_the_codec_is_compiled_with_the_cores_warnings(self):
        self.codec_tree()
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, sanitize=True)
        for mode in (plan.library, plan.test):
            for _, _, command in mode.datacore_jobs:
                # The core's -Wall -Wextra -Werror: unused parameters too.
                self.assertGreater(command.index("-Wunused-parameter"),
                                   command.index("-Wno-unused-parameter"))
                for flag in ("-std=c++20", "-fno-exceptions", "-fno-rtti",
                             "-fPIC", "-fvisibility=hidden",
                             "-D_GLIBCXX_ASSERTIONS", "-Werror"):
                    self.assertIn(flag, command)
                self.assertIn("-I" + self.repo, command)
                gen = os.path.join(mode.out, "gen-datacore")
                self.assertEqual(gen, command[command.index("-isystem") + 1])
        for _, _, command in plan.test.datacore_jobs:
            self.assertIn("-fsanitize=address,undefined", command)

    def test_only_the_codec_tests_see_the_generated_codec(self):
        self.codec_tree()
        self.write("repo/client/test/data_core_unittest.cc", "")
        self.write("repo/client/test/other_unittest.cc", "")
        lock = dict(self.datacore(),
                    sha256={"include/phi_host.proto": "ab" * 32})
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=lock)
        gen = os.path.join(out, "gen-datacore")
        digest = '-DPHI_DATACORE_PROTO_SHA256="%s"' % ("ab" * 32)
        # The codec's tests and the data core's (data_core_*).
        tests = {os.path.join(self.repo, "client/test", name) for name in
                 ("datacore_codec_unittest.cc", "data_core_unittest.cc")}
        for source, command in self.commands(plan.test.jobs).items():
            self.assertEqual(source in tests, gen in command, source)
            self.assertEqual(source in tests, digest in command, source)
        for command in self.commands(plan.library.jobs).values():
            self.assertNotIn(gen, command)

    def test_the_generated_codec_is_left_out_of_clang_tidy(self):
        self.codec_tree()
        plan = self.plan("x64", os.path.join(self.dir, "out"))
        generated = build_client.generated_sources(plan)
        for mode in (plan.library, plan.test):
            for source, _, _ in mode.datacore_jobs:
                self.assertEqual("/gen-datacore/" in source,
                                 source in generated, source)

    def test_the_codec_is_in_the_editors_database(self):
        wire = self.codec_tree()
        self.assertIn(wire, [entry["file"]
                             for entry in self.database("x64")])

    def test_without_datacore_no_codec_is_planned(self):
        plan = self.plan("x64", None)
        self.assertEqual([], plan.library.datacore_jobs)
        self.assertEqual([], plan.test.datacore_jobs)

    def test_the_codec_generator_reads_the_locked_schema_and_corpus(self):
        self.codec_tree()
        lock = dict(self.datacore(), host_corpus_sha256="cd" * 32)
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=lock)
        source = lock["source"]
        library = build_client.codec_command(plan.library, lock)
        self.assertEqual(
            [sys.executable,
             os.path.join(build_client.REPO_DIR,
                          "datacore/tools/gen_host_codec.py"),
             "--proto", os.path.join(source, "include/phi_host.proto"),
             "--out-dir", os.path.join(out, "gen-datacore/datacore/codec")],
            library)
        self.assertEqual(
            library + ["--corpus",
                       os.path.join(source, "compatibility/host/v1"),
                       "--corpus-sha256", "cd" * 32],
            build_client.codec_command(plan.test, lock))

    def test_a_lock_without_the_corpus_digest_fails_the_tests_build(self):
        self.codec_tree()
        lock = self.datacore()
        plan = self.plan("x64", None, datacore=lock)
        with self.assertRaises(SystemExit) as raised:
            build_client.codec_command(plan.test, lock)
        self.assertIn("host_corpus_sha256", str(raised.exception))

    def runtime_tree(self):
        self.codec_tree()
        for name in ("mount.cc", "phi_core_api.cc", "fake_core_api.cc"):
            self.write("repo/datacore/runtime/" + name, "")
        return {name: os.path.join(self.repo, "datacore/runtime", name)
                for name in ("mount.cc", "phi_core_api.cc",
                             "fake_core_api.cc")}

    def test_the_runtime_is_built_into_the_library_and_the_tests(self):
        runtime = self.runtime_tree()
        plan = self.plan("x64", os.path.join(self.dir, "out"))
        library = [job[0] for job in plan.library.datacore_jobs]
        test = [job[0] for job in plan.test.datacore_jobs]
        self.assertIn(runtime["mount.cc"], library)
        self.assertIn(runtime["phi_core_api.cc"], library)
        # The fake core is for the tests only.
        self.assertNotIn(runtime["fake_core_api.cc"], library)
        for source in runtime.values():
            self.assertIn(source, test)
            for mode in (plan.library, plan.test):
                self.assertNotIn(source, [job[0] for job in mode.jobs])

    def test_the_read_model_is_built_into_the_library_and_the_tests(self):
        # datacore/model: compiled like the codec and the
        # runtime, apart from the client's sources, with the codec's root.
        self.codec_tree()
        self.write("repo/datacore/model/read_model.cc", "")
        model = os.path.join(self.repo, "datacore/model/read_model.cc")
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=self.datacore())
        gen = "-isystem " + os.path.join(out, "gen-datacore")
        include = "-isystem " + os.path.join(self.dir, "dc", "include")
        for mode in (plan.library, plan.test):
            commands = self.commands(mode.datacore_jobs)
            self.assertIn(model, commands)
            self.assertIn(gen, " ".join(commands[model]))
            self.assertNotIn(include, " ".join(commands[model]))
            self.assertNotIn(model, [job[0] for job in mode.jobs])

    def test_the_sync_layer_is_built_into_the_library_and_the_tests(self):
        # datacore/sync: compiled like the read model.
        self.codec_tree()
        self.write("repo/datacore/sync/sync_router.cc", "")
        sync = os.path.join(self.repo, "datacore/sync/sync_router.cc")
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=self.datacore())
        gen = "-isystem " + os.path.join(out, "gen-datacore")
        include = "-isystem " + os.path.join(self.dir, "dc", "include")
        for mode in (plan.library, plan.test):
            commands = self.commands(mode.datacore_jobs)
            self.assertIn(sync, commands)
            self.assertIn(gen, " ".join(commands[sync]))
            self.assertNotIn(include, " ".join(commands[sync]))
            self.assertNotIn(sync, [job[0] for job in mode.jobs])

    def test_only_the_runtimes_core_file_sees_the_data_cores_header(self):
        runtime = self.runtime_tree()
        include = "-isystem " + os.path.join(self.dir, "dc", "include")
        plan = self.plan("x64", None, datacore=self.datacore())
        for mode in (plan.library, plan.test):
            for source, command in self.commands(mode.datacore_jobs).items():
                self.assertEqual(source == runtime["phi_core_api.cc"],
                                 include in " ".join(command), source)

    def test_the_kernel_tests_on_the_real_core_see_header_and_codec(self):
        self.codec_tree()
        self.write("repo/client/test/data_core_unittest.cc", "")
        self.write("repo/client/test/data_core_runtime_unittest.cc", "")
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=self.datacore())
        include = "-isystem " + os.path.join(self.dir, "dc", "include")
        gen = "-isystem " + os.path.join(out, "gen-datacore")
        commands = self.commands(plan.test.jobs)
        runtime = " ".join(commands[os.path.join(
            self.repo, "client/test/data_core_runtime_unittest.cc")])
        self.assertIn(include, runtime)
        self.assertIn(gen, runtime)
        self.assertIn("-DPHI_DATACORE_ABI_MINOR=64", runtime)
        other = " ".join(commands[os.path.join(
            self.repo, "client/test/data_core_unittest.cc")])
        self.assertIn(include, other)
        # Every data_core_* test sees the codec too: the client side of the
        # data core speaks its messages.
        self.assertIn(gen, other)

    def test_the_client_side_of_the_data_core_sees_the_codec(self):
        # client/store/data_core/ includes the kernel (datacore/runtime/),
        # whose headers include the generated codec.
        self.codec_tree()
        self.write("repo/client/store/data_core/mount_source.cc", "")
        self.write("repo/client/other.cc", "")
        self.write("repo/client/test/other_unittest.cc", "")
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, datacore=self.datacore())
        source = os.path.join(self.repo, "client/store/data_core/"
                              "mount_source.cc")
        for mode, gen_root in ((plan.library, os.path.join(out, "gen-datacore")),
                               (plan.test, os.path.join(out, "gen-datacore"))):
            gen = "-isystem " + gen_root
            commands = self.commands(mode.jobs)
            self.assertIn(gen, " ".join(commands[source]))
            for other in ("client/other.cc", "client/test/other_unittest.cc"):
                path = os.path.join(self.repo, other)
                if path in commands:
                    self.assertNotIn(gen, " ".join(commands[path]), path)

    def test_the_check_runs_the_datacore_tool_tests(self):
        self.write("repo/datacore/tools/gen_host_codec_test.py", "")
        self.write("repo/tools/x_test.py", "")
        steps, _ = build_client.check_steps(self.repo)
        self.assertIn(
            [sys.executable,
             os.path.join(self.repo, "datacore/tools/gen_host_codec_test.py")],
            [step.command for step in steps])

    def test_repository_without_sources_plans_no_compilation(self):
        empty = os.path.join(self.dir, "empty")
        os.makedirs(empty)
        plan = build_client.plan_build(
            build_client.checkout_framework(self.framework), "x64", None,
            repo=empty)
        self.assertEqual([], build_client.client_sources(empty))
        self.assertEqual([], plan.test.jobs)

    def test_the_overlay_demo_is_in_the_unit_tests_and_the_demo_library_only(self):
        self.write("repo/client/demo/overlay_demo.cc", "")
        demo = os.path.join(self.repo, "client/demo/overlay_demo.cc")

        shipped = self.plan("x64", None)
        with_demo = self.plan("x64", None, demo=True)
        # The unit tests always compile the demo (it is tested), the shipped
        # library never does, and only the demo library has its define.
        in_shipped = [e for e in build_client.compile_database(shipped)
                      if e["file"] == demo]
        self.assertEqual(1, len(in_shipped))  # The unit tests' copy only.
        self.assertNotIn("-DPHI_CLIENT_OVERLAY_DEMO", in_shipped[0]["arguments"])
        # The database keeps one entry per file, the library's first.
        demo_entries = [e for e in build_client.compile_database(with_demo)
                        if e["file"] == demo]
        self.assertEqual(1, len(demo_entries))
        self.assertIn("-DPHI_CLIENT_OVERLAY_DEMO", demo_entries[0]["arguments"])
        self.assertNotIn("-DPHI_CLIENT_OVERLAY_DEMO",
                         [a for e in build_client.compile_database(shipped)
                          for a in e["arguments"]])
        self.assertTrue(with_demo.library.out.endswith("-overlay-demo"))
        self.assertFalse(shipped.library.out.endswith("-overlay-demo"))

    def test_library_sources_target_the_requested_arch(self):
        self.assertIn("--target=aarch64-linux-gnu",
                      self.arguments("arm64", "client/phi_client_main.cc"))

    def test_test_sources_see_googletest(self):
        self.assertIn(
            "-I" + os.path.join(
                self.framework,
                "third_party/googletest/src/googletest/include"),
            self.arguments("arm64", "client/test/coordinator_unittest.cc"))

    def test_sanitized_tests_build_apart_with_asan_and_ubsan(self):
        plan = self.plan("x64", None, sanitize=True)
        out = os.path.join(self.repo, "out",
                           build_client.host_arch() + "-sanitize")
        self.assertEqual(out, plan.test.out)
        for _, obj, cmd in plan.test.jobs + plan.test.gtest_jobs:
            self.assertTrue(obj.startswith(out + os.sep), obj)
            self.assertIn("-fsanitize=address,undefined", cmd)
            self.assertIn("-fno-sanitize-recover=all", cmd)
        self.assertIn("-fsanitize=address,undefined", plan.test.link_flags)

    def test_sanitized_tests_build_apart_from_a_given_out(self):
        out = os.path.join(self.dir, "out")
        plan = self.plan("x64", out, sanitize=True)
        self.assertEqual(out + "-sanitize", plan.test.out)
        self.assertEqual(out, plan.library.out)

    def test_every_linked_object_gets_its_own_sections(self):
        # --gc-sections can drop only what sits in a section of its
        # own: every object the library, the unit tests and the seed tool
        # link is compiled with -ffunction-sections -fdata-sections.
        core = core_build.load_core(REPO_DIR)
        self.write("repo/client/seed_tool/seed_main.cc", "")
        for sanitize in (False, True):
            plan = self.plan("x64", None, core=core, sanitize=sanitize)
            library, test = plan.library, plan.test
            jobs = (library.jobs + library.core_jobs + library.vendor_jobs +
                    library.datacore_jobs + test.jobs + test.gtest_jobs +
                    test.link_jobs + test.seed_jobs + test.datacore_jobs)
            self.assertTrue(library.core_jobs and library.vendor_jobs and
                            test.link_jobs and test.seed_jobs)
            for source, _, cmd in jobs:
                for flag in ("-ffunction-sections", "-fdata-sections"):
                    self.assertIn(flag, cmd, source)

    def test_the_seed_tools_logic_is_compiled_into_the_unit_tests(self):
        # The seed tool's files other than its main are unit-tested, so
        # the tests link them; the tool gets them from the tests' objects
        # and compiles only its main itself. Neither is in the library.
        core = core_build.load_core(REPO_DIR)
        main = self.write("repo/client/seed_tool/seed_main.cc", "")
        logic = self.write("repo/client/seed_tool/seed_logic.cc", "")
        for sanitize in (False, True):
            plan = self.plan("x64", None, core=core, sanitize=sanitize)
            test_sources = [s for s, _, _ in plan.test.link_jobs]
            self.assertIn(logic, test_sources)
            self.assertNotIn(main, test_sources)
            self.assertEqual([main], [s for s, _, _ in plan.test.seed_jobs])
            library = [s for s, _, _ in plan.library.jobs +
                       plan.library.core_jobs]
            self.assertNotIn(logic, library)
            self.assertNotIn(main, library)

    def test_the_library_and_the_tests_link_with_section_gc(self):
        self.assertIn("-Wl,--gc-sections", build_client.LINK_FLAGS)
        for sanitize in (False, True):
            self.assertIn("-Wl,--gc-sections",
                          self.plan("x64", None, sanitize=sanitize)
                          .test.link_flags)

    def test_unsanitized_plan_is_unchanged(self):
        plan = self.plan("x64", None)
        self.assertEqual(
            os.path.join(self.repo, "out", build_client.host_arch()),
            plan.test.out)
        self.assertEqual(["-Wl,--gc-sections"], plan.test.link_flags)
        for _, _, cmd in plan.library.jobs + plan.test.jobs:
            self.assertNotIn("-fsanitize=address,undefined", cmd)

    def test_the_system_standard_library_needs_no_sysroot(self):
        self.write(
            "framework/third_party/llvm-build/Release+Asserts/bin/ld.lld", "")
        host = build_client.host_arch()
        plan = self.plan(host, None)
        self.assertEqual(["--target=" + build_client.TARGETS[host][0]],
                         plan.library.target_flags)
        self.assertIsNone(plan.library.sysroot)
        build_client.check_toolchain(plan.library)

    def test_a_cross_build_with_the_system_library_needs_the_cross_packages(
            self):
        self.write(
            "framework/third_party/llvm-build/Release+Asserts/bin/ld.lld", "")
        host = build_client.host_arch()
        other = "arm64" if host == "x64" else "x64"
        library = self.plan(other, None).library
        # The cross build uses the system clang's own cross GCC lookup: no
        # --sysroot (the cross glibc's linker scripts name absolute paths).
        self.assertEqual(["--target=" + build_client.TARGETS[other][0]],
                         library.target_flags)
        missing = os.path.join(self.dir, "no-such-cross-package")
        with unittest.mock.patch.dict(
                build_client.CROSS_SYSTEM,
                {other: ((missing,), "libfoo-cross")}):
            with self.assertRaises(SystemExit) as raised:
                build_client.check_toolchain(library)
        self.assertIn("libfoo-cross", str(raised.exception))
        self.assertIn(missing, str(raised.exception))
        present = self.write("cross/header", "")
        with unittest.mock.patch.dict(
                build_client.CROSS_SYSTEM,
                {other: ((present,), "libfoo-cross")}):
            build_client.check_toolchain(library)

    def test_each_arch_has_its_own_recorded_imports(self):
        self.assertEqual(build_client.IMPORTS, build_client.imports_path("x64"))
        self.assertEqual(
            os.path.join(os.path.dirname(build_client.IMPORTS),
                         "imports-arm64.txt"),
            build_client.imports_path("arm64"))

    @unittest.mock.patch.object(build_client, "SYSTEM_STDLIB", False)
    def test_only_the_mode_being_built_needs_its_toolchain(self):
        os.makedirs(os.path.join(
            self.framework, "build/linux/debian_bullseye_arm64-sysroot"))
        self.write(
            "framework/third_party/llvm-build/Release+Asserts/bin/ld.lld", "")
        plan = self.plan("arm64", None)
        build_client.check_toolchain(plan.library)
        plan = self.plan("x64", None)
        with self.assertRaises(SystemExit) as raised:
            build_client.check_toolchain(plan.library)
        self.assertIn("debian_bullseye_amd64-sysroot", str(raised.exception))


API = "chrome/browser/phinomenon/phi_framework"
KIT_COMMIT = "2f6aaab9a680de763988a74d6a9199d47d3dfaef"


def make_kit(root, arch="x64", abi=14, shell_abi=31, **info):
    """A framework kit as tools/fetch-framework.py leaves it in |root|:
    the interface headers under include/ and phi-framework.json."""
    api = os.path.join(root, "include", API)
    os.makedirs(api, exist_ok=True)
    with open(os.path.join(api, "phi_framework_api.h"), "w") as f:
        f.write("inline constexpr uint32_t kPhiFrameworkAbiVersion = %d;\n"
                % abi)
    with open(os.path.join(api, "phi_linux_shell_api.h"), "w") as f:
        f.write("inline constexpr uint32_t kPhiLinuxShellAbiVersion = %d;\n"
                % shell_abi)
    description = {"framework_commit": KIT_COMMIT,
                   "chrome_version": "158.0.8127.127", "abi_version": abi,
                   "linux_shell_abi_version": shell_abi, "arch": arch}
    description.update(info)
    with open(os.path.join(root, "phi-framework.json"), "w") as f:
        json.dump(description, f)
    return root


def kit_lock(path, src, commit=KIT_COMMIT, release=True):
    """A lock at |path| and, unless |src| is None, the checkout description
    beside it naming |src| and |commit|."""
    lock = {"abi_version": 14, "linux_shell_abi_version": 31}
    if src is not None:
        lock.update(kind="local-checkout", chromium_src=src, commit=commit)
    if release:
        lock["release"] = {
            "repository": "phibrowser/phibrowser-framework", "tag": "",
            "assets": {arch: {"name": "phi-browser-framework-linux-%s.tar.gz"
                              % arch, "sha256": ""}
                       for arch in ("x64", "arm64")}}
    framework_base.write_lock_pair(path, lock)
    return path


def executable(path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("#!/bin/sh\n")
    os.chmod(path, 0o755)
    return path


class FrameworkModeTest(TempDirTest):
    """choose_framework(): the framework checkout or a prebuilt kit."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        self.src = os.path.join(self.dir, "src")
        self.lock = kit_lock(self.write("framework.lock", ""), self.src)

    def choose(self, given=None):
        return build_client.choose_framework(self.lock, "x64", given,
                                             self.repo)

    def test_a_given_directory_is_a_kit(self):
        os.makedirs(self.src)
        kit = os.path.join(self.dir, "kit")
        self.assertEqual(("kit", kit), self.choose(kit))

    def test_the_locks_checkout_when_it_is_there(self):
        os.makedirs(self.src)
        make_kit(os.path.join(self.repo, "out", "framework-x64"))
        self.assertEqual(("checkout", self.src), self.choose())

    def test_else_the_fetched_kit_of_the_arch(self):
        kit = make_kit(os.path.join(self.repo, "out", "framework-x64"))
        self.assertEqual(("kit", kit), self.choose())

    def test_without_the_checkout_description_no_checkout_is_used(self):
        os.makedirs(self.src)
        kit_lock(self.lock, None)
        kit = make_kit(os.path.join(self.repo, "out", "framework-x64"))
        self.assertEqual(("kit", kit), self.choose())

    def test_without_description_or_kit_it_says_how_to_fetch_one(self):
        os.makedirs(self.src)
        kit_lock(self.lock, None)
        with self.assertRaises(SystemExit) as raised:
            self.choose()
        message = str(raised.exception)
        self.assertNotIn(self.src, message)
        self.assertIn("tools/fetch-framework.py", message)

    def test_neither_fails_naming_both_ways(self):
        with self.assertRaises(SystemExit) as raised:
            self.choose()
        message = str(raised.exception)
        self.assertIn(self.src, message)
        self.assertIn("tools/fetch-framework.py", message)
        self.assertIn(os.path.join(self.repo, "out", "framework-x64"),
                      message)


class KitModeTest(TempDirTest):
    """read_kit() and a plan against a kit: headers, ABI numbers, commit
    and version from the kit, tools from the system."""

    def setUp(self):
        super().setUp()
        self.kit = make_kit(os.path.join(self.dir, "kit"))
        self.lock = kit_lock(self.write("framework.lock", ""),
                             os.path.join(self.dir, "none"))
        self.repo = os.path.join(self.dir, "repo")
        for path in ("client/phi_client_main.cc",
                     "client/test/coordinator_unittest.cc"):
            self.write("repo/" + path, "")
        self.llvm = os.path.join(self.dir, "llvm")
        for name in ("ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy"):
            executable(os.path.join(self.llvm, name))
        self.gtest = os.path.join(self.dir, "googletest")
        self.write("googletest/src/gtest-all.cc", "")
        patcher = unittest.mock.patch.dict(os.environ, {
            "PHI_LLVM_BIN": self.llvm, "PHI_GTEST_SRC": self.gtest})
        patcher.start()
        self.addCleanup(patcher.stop)

    def read(self, strict=False):
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            result = build_client.read_kit(self.kit, self.lock, "x64",
                                           strict)
        self.warning = stderr.getvalue()
        return result

    def test_commit_and_version_come_from_the_kit(self):
        self.assertEqual((KIT_COMMIT, "158.0.8127.127"), self.read())
        self.assertEqual("", self.warning)

    def test_the_version_flags_are_the_kits(self):
        head, version = self.read()
        self.assertEqual(
            ['-DPHI_CLIENT_CHROMIUM_VERSION="158.0.8127.127"',
             '-DPHI_CLIENT_FRAMEWORK_COMMIT="2f6aaab9a680"'],
            framework_version.flags_for(version, head))

    def test_headers_with_other_abi_numbers_than_the_lock_fail(self):
        for abi, shell_abi, constant in ((15, 31, "kPhiFrameworkAbiVersion"),
                                         (14, 30,
                                          "kPhiLinuxShellAbiVersion")):
            with self.subTest(constant):
                make_kit(self.kit, abi=abi, shell_abi=shell_abi)
                with self.assertRaises(SystemExit) as raised:
                    self.read()
                self.assertIn(constant, str(raised.exception))

    def test_a_description_that_differs_from_the_headers_fails(self):
        make_kit(self.kit)
        with open(os.path.join(self.kit, "phi-framework.json")) as f:
            info = json.load(f)
        info["linux_shell_abi_version"] = 30
        with open(os.path.join(self.kit, "phi-framework.json"), "w") as f:
            json.dump(info, f)
        with self.assertRaises(SystemExit) as raised:
            self.read()
        self.assertIn("phi-framework.json", str(raised.exception))
        self.assertIn("linux_shell_abi_version", str(raised.exception))

    def test_a_kit_of_another_arch_fails(self):
        make_kit(self.kit, arch="arm64")
        with self.assertRaises(SystemExit) as raised:
            self.read()
        self.assertIn("arm64", str(raised.exception))

    def test_a_lock_without_release_fails(self):
        kit_lock(self.lock, os.path.join(self.dir, "none"), release=False)
        with self.assertRaises(SystemExit) as raised:
            self.read()
        self.assertIn("release", str(raised.exception))

    def test_without_a_described_commit_the_kit_builds_quietly(self):
        # A clone has no checkout description: the release pins the kit.
        kit_lock(self.lock, None)
        self.assertEqual((KIT_COMMIT, "158.0.8127.127"),
                         self.read(strict=True))
        self.assertEqual("", self.warning)

    def test_a_kit_of_another_commit_warns_and_fails_a_strict_build(self):
        other = "1" * 40
        kit_lock(self.lock, os.path.join(self.dir, "none"), commit=other)
        self.assertEqual(KIT_COMMIT, self.read()[0])
        self.assertIn(KIT_COMMIT, self.warning)
        self.assertIn(other, self.warning)
        with self.assertRaises(SystemExit) as raised:
            self.read(strict=True)
        self.assertIn(other, str(raised.exception))

    def plan(self, **kwargs):
        return build_client.plan_build(build_client.kit_framework(self.kit),
                                       "x64", os.path.join(self.dir, "out"),
                                       repo=self.repo, **kwargs)

    def test_the_sources_see_the_kits_headers(self):
        plan = self.plan()
        self.assertEqual(
            os.path.join(self.kit, "include", API),
            os.readlink(os.path.join(plan.library.shim, API)))

    def test_the_plan_takes_the_systems_tools(self):
        plan = self.plan()
        self.assertEqual(os.path.join(self.llvm, "ld.lld"),
                         plan.library.llvm.lld)
        self.assertEqual(os.path.join(self.llvm, "llvm-nm"),
                         plan.test.llvm.nm)

    def test_the_tests_take_the_given_googletest(self):
        plan = self.plan()
        self.assertEqual(
            [os.path.join(self.gtest, "src", "gtest-all.cc"),
             os.path.join(self.gtest, "src", "gtest_main.cc")],
            [source for source, _, _ in plan.test.gtest_jobs])
        # A googletest without include/ (libgtest-dev): the system's.
        for _, _, cmd in plan.test.jobs:
            self.assertNotIn("-I" + os.path.join(self.gtest, "include"), cmd)
        self.write("googletest/include/gtest/gtest.h", "")
        for _, _, cmd in self.plan().test.jobs:
            self.assertIn("-I" + os.path.join(self.gtest, "include"), cmd)


class LlvmToolsTest(TempDirTest):
    """find_llvm_tools(): the linker and the LLVM tools in kit mode."""

    def find(self, **environ):
        return build_client.find_llvm_tools(environ)

    def test_a_given_directory_wins(self):
        given = os.path.join(self.dir, "given")
        for name in ("ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy"):
            executable(os.path.join(given, name))
            executable(os.path.join(self.dir, "path", name))
        tools = self.find(PHI_LLVM_BIN=given,
                          PATH=os.path.join(self.dir, "path"))
        self.assertEqual(
            [os.path.join(given, n) for n in ("ld.lld", "llvm-ar", "llvm-nm",
                                              "llvm-objcopy")],
            [tools.lld, tools.ar, tools.nm, tools.objcopy])

    def test_a_given_directory_short_of_a_tool_fails_naming_it(self):
        given = os.path.join(self.dir, "given")
        executable(os.path.join(given, "ld.lld"))
        with self.assertRaises(SystemExit) as raised:
            self.find(PHI_LLVM_BIN=given, PATH="")
        self.assertIn("llvm-ar", str(raised.exception))

    def test_the_linker_can_be_named_alone(self):
        path = os.path.join(self.dir, "path")
        for name in ("ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy"):
            executable(os.path.join(path, name))
        lld = executable(os.path.join(self.dir, "mine", "ld.lld"))
        tools = self.find(PHI_LLD=lld, PATH=path)
        self.assertEqual(lld, tools.lld)
        self.assertEqual(os.path.join(path, "llvm-ar"), tools.ar)

    def test_path_gives_the_unversioned_name_else_the_highest_suffix(self):
        first, second = (os.path.join(self.dir, d) for d in ("a", "b"))
        executable(os.path.join(first, "ld.lld-17"))
        executable(os.path.join(second, "ld.lld-18"))
        executable(os.path.join(second, "llvm-ar-9"))
        executable(os.path.join(second, "llvm-ar-18"))
        self.write("b/llvm-ar-19", "")  # not executable
        executable(os.path.join(first, "llvm-nm-18"))
        executable(os.path.join(second, "llvm-nm"))
        executable(os.path.join(first, "llvm-objcopy-18"))
        tools = self.find(PATH=first + os.pathsep + second)
        self.assertEqual(os.path.join(second, "ld.lld-18"), tools.lld)
        self.assertEqual(os.path.join(second, "llvm-ar-18"), tools.ar)
        self.assertEqual(os.path.join(second, "llvm-nm"), tools.nm)
        self.assertEqual(os.path.join(first, "llvm-objcopy-18"),
                         tools.objcopy)

    def test_a_missing_tool_fails_naming_the_packages(self):
        with self.assertRaises(SystemExit) as raised:
            self.find(PATH=os.path.join(self.dir, "empty"))
        self.assertIn("ld.lld", str(raised.exception))
        self.assertIn("apt install lld llvm", str(raised.exception))

    def test_the_checkout_gives_its_own_tools(self):
        tools = build_client.checkout_framework("/fw/src").llvm
        directory = "/fw/src/third_party/llvm-build/Release+Asserts/bin"
        self.assertEqual(
            [os.path.join(directory, n) for n in ("ld.lld", "llvm-ar",
                                                  "llvm-nm", "llvm-objcopy")],
            [tools.lld, tools.ar, tools.nm, tools.objcopy])


class GoogletestTest(TempDirTest):
    """find_gtest() and check_gtest(): googletest in kit mode."""

    def test_the_variable_else_the_system_package(self):
        self.assertEqual("/x/googletest",
                         build_client.find_gtest({"PHI_GTEST_SRC":
                                                  "/x/googletest"}))
        self.assertEqual("/usr/src/googletest/googletest",
                         build_client.find_gtest({}))

    def test_a_kit_build_without_googletest_fails_naming_the_package(self):
        llvm = os.path.join(self.dir, "llvm")
        for name in ("ld.lld", "llvm-ar", "llvm-nm", "llvm-objcopy"):
            executable(os.path.join(llvm, name))
        framework = build_client.kit_framework(self.dir, {
            "PHI_LLVM_BIN": llvm,
            "PHI_GTEST_SRC": os.path.join(self.dir, "none")})
        with self.assertRaises(SystemExit) as raised:
            build_client.check_gtest(framework)
        self.assertIn("libgtest-dev", str(raised.exception))
        self.write("none/src/gtest-all.cc", "")
        build_client.check_gtest(framework)


class KitRefusalTest(TempDirTest):
    """The options that need the framework's source are refused in one
    line in kit mode."""

    def setUp(self):
        super().setUp()
        shutil.copy(os.path.join(REPO_DIR, "build-client.py"), self.dir)
        shutil.copytree(os.path.join(REPO_DIR, "tools"),
                        os.path.join(self.dir, "tools"),
                        ignore=shutil.ignore_patterns("*_test.py",
                                                      "__pycache__"))
        self.write("client/a.cc", "int a = 1;\n")
        kit_lock(os.path.join(self.dir, "framework.lock"),
                 os.path.join(self.dir, "none"))
        make_kit(os.path.join(self.dir, "out",
                              "framework-" + build_client.host_arch()))

    def test_each_option_that_needs_the_framework_source_is_refused(self):
        for option in ("--check-shell", "--tidy", "--stamp-build=5"):
            option, _, value = option.partition("=")
            with self.subTest(option):
                result = subprocess.run(
                    [sys.executable, "-B",
                     os.path.join(self.dir, "build-client.py"), option]
                    + ([value] if value else []),
                    capture_output=True, text=True)
                self.assertEqual(1, result.returncode, result.stdout)
                self.assertEqual(
                    "build-client: %s needs a checkout of the framework's "
                    "source (docs/BUILD.md, \"What needs the framework's "
                    "source\")\n" % option, result.stderr)


class CheckoutPlanGuardTest(TempDirTest):
    """A guard: the plan of a fixture checkout is the one the build had
    before kit mode came, so the library built from a checkout stays the
    same.
    Change PLAN_SHA256 only when a change of the plan is meant."""

    PLAN_SHA256 = ("a87e44e8e7e6d1f62e7c908620d0df13ef1adb7ee2bf9025640e3f33d5"
                   "cbeaeb")

    @unittest.skipUnless(build_client.host_arch() == "x64",
                         "the recorded plan is an x64 host's")
    def test_the_checkout_plan_is_unchanged(self):
        repo = os.path.join(self.dir, "repo")
        for path in ("client/phi_client_main.cc", "client/phi_coordinator.cc",
                     "client/test/coordinator_unittest.cc",
                     "client/store/data_core/x.cc",
                     "client/test/data_core_x_unittest.cc",
                     "datacore/codec/c.cc", "client/load_test/load_test.cc",
                     "client/phi_version.cc"):
            self.write("repo/" + path, "")
        datacore = {"source": "/dc/src", "vendor": "/dc/vendor",
                    "abi": "1.66",
                    "sha256": {"include/phi_host.proto": "ab" * 32}}
        with unittest.mock.patch.object(build_client.datacore_build,
                                        "bundled_sqlite_version",
                                        return_value="3.0.0"):
            plan = build_client.plan_build(
                build_client.checkout_framework(
                    os.path.join(self.dir, "framework")), "x64", None,
                repo=repo, framework_flags=["-DV=1"], datacore=datacore)

        def norm(value):
            return json.loads(json.dumps(value).replace(self.dir, "<tmp>")
                              .replace(CLANG, "<clang>"))

        found = {}
        for name in ("library", "test"):
            mode = getattr(plan, name)
            found[name] = {key: norm(getattr(mode, key)) for key in (
                "jobs", "datacore_jobs", "out", "shim", "target_flags",
                "sysroot")}
            found[name]["lld"] = norm(mode.llvm.lld)
            found[name]["link"] = norm(os.readlink(os.path.join(mode.shim,
                                                                API)))
        for key in ("gtest_jobs", "host_jobs", "link_flags"):
            found["test"][key] = norm(getattr(plan.test, key))
        self.assertEqual(self.PLAN_SHA256, hashlib.sha256(json.dumps(
            found, sort_keys=True).encode()).hexdigest())


def use_store(case, directory):
    """|case|'s tidy() runs use the store in |directory|, never the shared
    one, and leave out what they would."""
    environment = unittest.mock.patch.dict(os.environ,
                                           {"PHI_TIDY_CACHE": directory})
    environment.start()
    case.addCleanup(environment.stop)
    os.environ.pop("PHI_TIDY_ALL", None)


class TidyJobsTest(unittest.TestCase):
    """How many clang-tidy processes tidy() runs at a time."""

    CAP = 32

    def jobs(self, cpus, setting=None):
        """The jobs tidy() asks run_all for on a host with |cpus| CPUs and
        PHI_TIDY_JOBS set to |setting| (None: unset)."""
        asked = []

        def run_all(commands, jobs):
            asked.append(jobs)
            return [(0, "")] * len(commands)

        with unittest.mock.patch.object(build_client, "run_all", run_all), \
                unittest.mock.patch.object(build_client.os, "cpu_count",
                                           lambda: cpus), \
                unittest.mock.patch.dict(os.environ), \
                contextlib.redirect_stdout(io.StringIO()):
            os.environ.pop("PHI_TIDY_JOBS", None)
            os.environ.pop("PHI_TIDY_ALL", None)
            # No such repository, so nothing is read or recorded.
            os.environ["PHI_TIDY_CACHE"] = "/repo/store"
            if setting is not None:
                os.environ["PHI_TIDY_JOBS"] = setting
            build_client.tidy("clang-tidy", "/repo", ["/repo/a.cc"])
        return asked[0]

    def test_a_host_with_many_cpus_is_capped(self):
        self.assertEqual(self.CAP, self.jobs(128))

    def test_a_host_with_few_cpus_runs_one_per_cpu(self):
        self.assertEqual(4, self.jobs(4))

    def test_the_variable_overrides_in_both_directions(self):
        self.assertEqual(8, self.jobs(128, "8"))
        self.assertEqual(100, self.jobs(4, "100"))

    def test_any_other_value_fails_naming_the_variable(self):
        for setting in ("0", "x", "", "-1", "2.5", " 8"):
            with self.subTest(setting=setting):
                with self.assertRaises(SystemExit) as raised:
                    self.jobs(128, setting)
                self.assertEqual(
                    "build-client: PHI_TIDY_JOBS must be a positive "
                    "integer, not %r" % setting, str(raised.exception))


@unittest.skipUnless(shutil.which(build_client.CLANG_TIDY),
                     "needs " + build_client.CLANG_TIDY)
class TidyTest(TempDirTest):
    """--tidy: the repository's .clang-tidy on sources in a temporary
    repository with its own compile database."""

    def setUp(self):
        super().setUp()
        shutil.copy(os.path.join(REPO_DIR, ".clang-tidy"), self.dir)
        use_store(self, os.path.join(self.dir, "store"))

    def tidy(self, *names):
        files = [os.path.join(self.dir, name) for name in names]
        self.write("compile_commands.json", json.dumps([
            {"directory": self.dir, "file": f,
             "arguments": [CLANG, "-std=c++20", "-c", f]} for f in files]))
        out = io.StringIO()
        with contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(out):
            passed = build_client.tidy(build_client.CLANG_TIDY, self.dir,
                                       files)
        return passed, out.getvalue()

    def test_use_after_move_fails_naming_file_line_and_check(self):
        self.write("a.cc", "#include <string>\n"
                           "#include <utility>\n"
                           "std::string Take(std::string s) {\n"
                           "  std::string t = std::move(s);\n"
                           "  return s + t;\n"
                           "}\n")
        passed, out = self.tidy("a.cc")
        self.assertFalse(passed)
        self.assertIn("a.cc:5:10:", out)
        self.assertIn("[bugprone-use-after-move", out)

    def test_clang_tidys_extra_arguments_only_set_warnings(self):
        # The list of a unit's files is taken without them: one that defines
        # or includes would need dependencies() to apply it.
        with open(os.path.join(REPO_DIR, ".clang-tidy")) as f:
            config = f.read()
        self.assertNotIn("ExtraArgsBefore", config)
        extra = config.split("\nExtraArgs:\n", 1)[1].split("\n...", 1)[0]
        for line in extra.splitlines():
            if not line.strip().startswith("#"):
                self.assertRegex(line, r"^  - -W[a-z0-9=-]+$")

    def test_clean_source_passes_with_only_the_count(self):
        self.write("a.cc", "#include <string>\n"
                           "std::string Echo(const std::string& a) {\n"
                           "  return a;\n"
                           "}\n")
        self.assertEqual(
            (True, "build-client: tidy: 1 of 1 units run, 0 unchanged since "
                   "a clean run\n"), self.tidy("a.cc"))

    def test_repository_header_is_checked_by_the_sources_including_it(self):
        self.write("b.h", "#ifndef B_H_\n#define B_H_\n"
                          "inline int bad_name() { return 1; }\n"
                          "#endif  // B_H_\n")
        self.write("a.cc", "#include \"b.h\"\n"
                           "int Use() { return bad_name(); }\n")
        passed, out = self.tidy("a.cc")
        self.assertFalse(passed)
        self.assertIn("b.h:3:12:", out)
        self.assertIn("[readability-identifier-naming", out)

    def test_a_finding_put_into_a_header_fails_the_next_run(self):
        header = ("#ifndef B_H_\n#define B_H_\n"
                  "inline int %s() { return 1; }\n"
                  "inline int Answer() { return 42; }\n"
                  "#endif  // B_H_\n")
        self.write("b.h", header % "Other")
        self.write("a.cc", "#include \"b.h\"\n"
                           "int Use() { return Answer(); }\n")
        passed, out = self.tidy("a.cc")
        self.assertTrue(passed, out)
        self.write("b.h", header % "bad_name")
        passed, out = self.tidy("a.cc")
        self.assertFalse(passed, out)
        self.assertIn("b.h:3:12:", out)
        self.assertIn("[readability-identifier-naming", out)


class TidyStoreTest(TempDirTest):
    """tidy() skips a unit that was clean and of which nothing clang-tidy
    reads has changed. A stand-in clang-tidy logs the units it is given, the
    dependency lists come from the host clang++; the repository, a stand-in
    framework checkout and the store are all temporary."""

    # Finds something in a unit whose text says FINDING.
    FAKE = ("#!%s\n"
            "import os, sys\n"
            "if sys.argv[1:] == ['--version']:\n"
            "    print(open(%r).read())\n"
            "    sys.exit(0)\n"
            "with open(%r, 'a') as f:\n"
            "    f.write(os.path.basename(sys.argv[-1]) + '\\n')\n"
            "unit = open(sys.argv[-1]).read()\n"
            "if os.path.exists(%r):\n"
            "    if open(%r).read() == os.path.basename(sys.argv[-1]):\n"
            "        unit = 'FINDING'\n"
            "edit = os.path.join(os.path.dirname(%r), 'edit')\n"
            "if os.path.exists(edit):\n"
            "    with open(open(edit).read(), 'a') as f:\n"
            "        f.write('// edited meanwhile\\n')\n"
            "rewrite = os.path.join(os.path.dirname(%r), 'rewrite')\n"
            "if os.path.exists(rewrite):\n"
            "    open(open(rewrite).read(), 'w').write('[half')\n"
            "    import json\n"
            "    json.load(open(sys.argv[2] + '/compile_commands.json'))\n"
            "if 'FINDING' in unit:\n"
            "    print(sys.argv[-1] + ':1:1: error: planted [x-check]')\n"
            "    sys.exit(1)\n")

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        self.framework = os.path.join(self.dir, "framework")
        self.store = os.path.join(self.dir, "store")
        self.log = os.path.join(self.dir, "ran")
        self.version = self.write("version", "LLVM version 18.1.3\n")
        planted = os.path.join(self.dir, "planted")
        self.fake = self.write("clang-tidy", self.FAKE % (
            sys.executable, self.version, self.log, planted, planted, planted, planted))
        os.chmod(self.fake, 0o755)
        use_store(self, self.store)
        self.units = ["a.cc", "b.cc"]
        self.defines = {}  # unit name -> extra compile arguments
        self.write("repo/.clang-tidy", "Checks: 'bugprone-*'\n")
        # a.cc includes direct.h, which includes nested.h; b.cc nothing.
        self.write("repo/direct.h", '#include "nested.h"\n')
        self.write("repo/nested.h", "int Nested();\n")
        self.write("repo/a.cc", '#include "direct.h"\nint a = 1;\n')
        self.write("repo/b.cc", "int b = 1;\n")

    def database(self, repo):
        files = [os.path.join(repo, name) for name in self.units]
        with open(os.path.join(repo, "compile_commands.json"), "w") as f:
            json.dump([
                {"directory": repo, "file": path, "arguments": [
                    CLANG, "-std=c++20", "-I" + repo,
                    "-I" + os.path.join(self.framework, "include")] +
                    self.defines.get(name, []) +
                    ["-MD", "-c", path, "-o",
                     os.path.join(repo, "out", name + ".o")]}
                for name, path in zip(self.units, files)], f)
        return files

    def tidy(self, repo=None):
        """(passed, the units that reached clang-tidy, the output)."""
        repo = repo or self.repo
        files = self.database(repo)
        if os.path.exists(self.log):
            os.remove(self.log)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            passed = build_client.tidy(self.fake, repo, files,
                                       self.framework)
        ran = []
        if os.path.exists(self.log):
            with open(self.log) as f:
                ran = sorted(f.read().split())
        return passed, ran, out.getvalue()

    def ran(self):
        passed, ran, out = self.tidy()
        self.assertTrue(passed, out)
        return ran

    def test_nothing_changed_runs_no_unit_and_passes(self):
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        self.assertEqual([], self.ran())

    def test_a_changed_source_runs_only_that_unit(self):
        self.ran()
        self.write("repo/b.cc", "int b = 2;\n")
        self.assertEqual(["b.cc"], self.ran())

    def test_a_changed_header_runs_the_units_that_include_it(self):
        self.ran()
        self.write("repo/nested.h", "int Nested(int);\n")  # through direct.h
        self.assertEqual(["a.cc"], self.ran())
        self.write("repo/direct.h", '#include "nested.h"\nint Direct();\n')
        self.assertEqual(["a.cc"], self.ran())

    def test_a_changed_clang_tidy_file_runs_every_unit(self):
        self.ran()
        self.write("repo/.clang-tidy", "Checks: 'performance-*'\n")
        self.assertEqual(["a.cc", "b.cc"], self.ran())

    def test_a_clang_tidy_file_beside_a_header_runs_its_includers(self):
        # readability-identifier-naming takes the .clang-tidy of a header's
        # own directory chain.
        self.write("repo/sub/deep/h.h", "int Deep();\n")
        self.write("repo/a.cc", '#include "sub/deep/h.h"\n')
        self.ran()
        self.write("repo/sub/.clang-tidy", "InheritParentConfig: true\n")
        self.assertEqual(["a.cc"], self.ran())

    def test_a_clang_tidy_file_in_the_framework_runs_its_includers(self):
        self.write("framework/include/abi/api.h", "int Api();\n")
        self.write("repo/a.cc", '#include "abi/api.h"\n')
        self.ran()
        self.write("framework/.clang-tidy", "Checks: '-*'\n")
        self.assertEqual(["a.cc"], self.ran())

    def test_a_header_only_clang_tidy_reads_is_part_of_the_unit(self):
        # clang-tidy parses with __clang_analyzer__ defined.
        self.write("repo/analyzer.h", "int Analyzer();\n")
        self.write("repo/b.cc", "#ifdef __clang_analyzer__\n"
                                '#include "analyzer.h"\n'
                                "#endif\n")
        self.ran()
        self.write("repo/analyzer.h", "int Analyzer(int);\n")
        self.assertEqual(["b.cc"], self.ran())

    def test_a_changed_compile_command_runs_that_unit(self):
        self.ran()
        self.defines["b.cc"] = ["-DNEW=1"]
        self.assertEqual(["b.cc"], self.ran())

    def test_another_clang_tidy_version_runs_every_unit(self):
        self.ran()
        self.write("version", "LLVM version 18.1.4\n")
        self.assertEqual(["a.cc", "b.cc"], self.ran())

    def test_a_unit_with_findings_runs_and_prints_them_every_time(self):
        self.write("repo/b.cc", "int b;  // FINDING\n")
        for expected in (["a.cc", "b.cc"], ["b.cc"], ["b.cc"]):
            passed, ran, out = self.tidy()
            self.assertFalse(passed)
            self.assertEqual(expected, ran)
            self.assertIn("b.cc:1:1: error: planted [x-check]", out)

    def test_the_same_tree_elsewhere_runs_no_unit(self):
        self.ran()
        other = os.path.join(self.dir, "elsewhere", "checkout")
        shutil.copytree(self.repo, other)
        passed, ran, out = self.tidy(other)
        self.assertTrue(passed, out)
        self.assertEqual([], ran)

    def test_a_removed_nolint_comment_runs_the_unit(self):
        self.write("repo/b.cc", "int b = 1;  // NOLINT\n")
        self.ran()
        self.write("repo/b.cc", "int b = 1;\n")
        self.assertEqual(["b.cc"], self.ran())

    def test_a_header_that_takes_anothers_place_runs_the_unit(self):
        # <api.h> comes from the framework until the repository, earlier on
        # the include path, has one with the same text.
        self.write("framework/include/api.h", "int Api();\n")
        self.write("repo/b.cc", "#include <api.h>\n")
        self.ran()
        self.write("repo/api.h", "int Api();\n")
        self.assertEqual(["b.cc"], self.ran())

    def test_another_key_recipe_runs_every_unit(self):
        self.ran()
        with unittest.mock.patch.object(build_client, "TIDY_CACHE_FORMAT",
                                        "another"):
            self.assertEqual(["a.cc", "b.cc"], self.ran())

    def test_every_run_says_how_many_units_ran_and_were_unchanged(self):
        self.assertEqual("build-client: tidy: 2 of 2 units run, 0 unchanged "
                         "since a clean run\n", self.tidy()[2])
        self.write("repo/b.cc", "int b = 2;\n")
        self.assertEqual("build-client: tidy: 1 of 2 units run, 1 unchanged "
                         "since a clean run\n", self.tidy()[2])

    def test_every_unit_runs_when_told_to(self):
        self.ran()
        os.environ["PHI_TIDY_ALL"] = "1"
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        del os.environ["PHI_TIDY_ALL"]
        self.assertEqual([], self.ran())  # They stay recorded.

    def test_every_unit_run_records_the_clean_ones(self):
        os.environ["PHI_TIDY_ALL"] = "1"
        self.ran()
        del os.environ["PHI_TIDY_ALL"]
        self.assertEqual([], self.ran())

    def test_a_recorded_unit_with_findings_fails_naming_it_and_is_dropped(
            self):
        self.ran()
        # Something the key does not see: what a broken store looks like.
        self.write("planted", "b.cc")
        self.assertEqual((True, []), self.tidy()[:2])  # The entry is a hit.
        os.environ["PHI_TIDY_ALL"] = "1"
        passed, ran, out = self.tidy()
        self.assertFalse(passed)
        self.assertEqual(["a.cc", "b.cc"], ran)
        self.assertIn("b.cc:1:1: error: planted [x-check]", out)
        self.assertIn("build-client: tidy: b.cc failed although the store "
                      "recorded it clean; entry removed\n", out)
        self.assertNotIn("a.cc failed", out)
        del os.environ["PHI_TIDY_ALL"]
        self.assertEqual(["b.cc"], self.tidy()[1])

    def test_any_other_value_of_the_every_unit_variable_fails_naming_it(
            self):
        for setting in ("0", "yes", ""):
            with self.subTest(setting=setting):
                os.environ["PHI_TIDY_ALL"] = setting
                with self.assertRaises(SystemExit) as raised:
                    self.tidy()
                self.assertEqual("build-client: PHI_TIDY_ALL must be 1 or "
                                 "unset, not %r" % setting,
                                 str(raised.exception))

    def test_the_store_is_under_the_users_cache_unless_named(self):
        del os.environ["PHI_TIDY_CACHE"]
        for variables, store in (
                ({"XDG_CACHE_HOME": os.path.join(self.dir, "xdg")},
                 "xdg/phi-linux-client/tidy"),
                ({"HOME": os.path.join(self.dir, "home")},
                 "home/.cache/phi-linux-client/tidy")):
            with self.subTest(store), \
                    unittest.mock.patch.dict(os.environ, variables):
                if "HOME" in variables:
                    os.environ.pop("XDG_CACHE_HOME", None)
                self.ran()
                self.assertEqual(
                    2, len(os.listdir(os.path.join(self.dir, store))))

    def verdicts_without_a_usable_store(self):
        """Clean passes and a finding fails, every unit run each time, one
        note each run."""
        for text, passes in (("int b = 1;\n", True),
                             ("int b = 1;\n", True),
                             ("int b;  // FINDING\n", False)):
            self.write("repo/b.cc", text)
            passed, ran, out = self.tidy()
            self.assertEqual((passes, ["a.cc", "b.cc"]), (passed, ran), out)
            self.assertEqual(1, out.count("build-client: tidy: cannot use "
                                          "the store " + self.store), out)

    def test_a_store_that_is_a_file_changes_no_verdict(self):
        self.write("store", "not a directory\n")
        self.verdicts_without_a_usable_store()

    def test_a_read_only_store_changes_no_verdict(self):
        os.mkdir(self.store, 0o500)
        self.addCleanup(os.chmod, self.store, 0o700)
        self.verdicts_without_a_usable_store()

    def test_an_entry_that_cannot_be_read_or_is_not_ours_is_a_miss(self):
        self.ran()
        for name in os.listdir(self.store):
            with open(os.path.join(self.store, name), "w") as f:
                f.write("something else\n")
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        for name in os.listdir(self.store):
            os.chmod(os.path.join(self.store, name), 0)
        passed, ran, out = self.tidy()
        self.assertEqual((True, ["a.cc", "b.cc"]), (passed, ran), out)
        self.assertIn("build-client: tidy: cannot use the store", out)

    def test_a_unit_without_a_dependency_list_is_never_recorded(self):
        self.write("repo/b.cc", '#include "no_such_header.h"\n')
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        self.assertEqual(["b.cc"], self.ran())

    def test_without_clang_tidys_version_nothing_is_recorded(self):
        os.remove(self.version)  # The stand-in's --version now fails.
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        self.assertEqual(["a.cc", "b.cc"], self.ran())

    def test_a_clang_tidy_that_cannot_start_fails_and_records_nothing(self):
        os.chmod(self.fake, 0o644)
        passed, _, out = self.tidy()
        self.assertFalse(passed, out)
        self.assertFalse(os.path.exists(self.store))

    def test_a_unit_edited_while_it_was_analysed_is_not_recorded(self):
        header = os.path.join(self.repo, "nested.h")
        with open(header) as f:
            before = f.read()
        self.write("edit", header)
        self.ran()
        os.remove(os.path.join(self.dir, "edit"))
        # Back to what it was keyed on, which no run has analysed.
        self.write("repo/nested.h", before)
        self.assertEqual(["a.cc"], self.ran())

    def test_a_bad_entry_in_a_read_only_store_is_not_believed(self):
        self.ran()
        self.write("planted", "b.cc")  # b.cc is recorded and is not clean.
        os.chmod(self.store, 0o500)
        self.addCleanup(os.chmod, self.store, 0o700)
        for _ in range(2):
            passed, ran, out = self.tidy()
            self.assertEqual((False, ["a.cc", "b.cc"]), (passed, ran), out)
            self.assertNotIn("entry removed", out)

    def test_the_database_rewritten_under_a_run_does_not_reach_it(self):
        # Another build-client.py run in the checkout rewrites it.
        self.write("rewrite",
                   os.path.join(self.repo, "compile_commands.json"))
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        os.remove(os.path.join(self.dir, "rewrite"))
        self.assertEqual([], self.ran())

    def test_a_unit_whose_list_lacks_its_source_is_never_recorded(self):
        # With -MF the rule goes to that file: the compiler succeeds and
        # prints nothing.
        self.defines["b.cc"] = ["-MF", os.path.join(self.dir, "rule.d")]
        self.assertEqual(["a.cc", "b.cc"], self.ran())
        self.assertEqual(1, len(os.listdir(self.store)))  # a.cc alone
        self.assertEqual(["b.cc"], self.ran())
        self.write("repo/b.cc", "int b = 2;\n")
        self.assertEqual(["b.cc"], self.ran())
        self.assertEqual(["b.cc"], self.ran())


def framework_clang_format():
    """The framework's clang-format, which the fast check uses, or None."""
    try:
        src = framework_base.chromium_src(build_client.LOCK)
    except framework_base.FrameworkBaseError:
        return None
    path = build_client.clang_format_path(src)
    return path if os.path.exists(path) else None


CLANG_FORMAT = framework_clang_format()


# What the checks print for a part they leave out in a plain clone.
NEEDS_SOURCE = ("needs a checkout of the framework's source (docs/BUILD.md, "
                "\"What needs the framework's source\")")
NEEDS_CLANG_FORMAT = "needs the framework's clang-format and npm"


class CheckRepoTest(TempDirTest):
    """A small git repository shaped like this one, whose ui/package.json
    scripts stand in for tsc, eslint, stylelint and prettier."""

    SCRIPTS = {"typecheck": "exit 0", "lint": "exit 0", "lint:css": "exit 0",
               "format:check": "exit 0"}

    def setUp(self):
        super().setUp()
        self.write(".clang-format", "BasedOnStyle: Chromium\n")
        self.write("phi-client-core/.clang-format", "BasedOnStyle: Chromium\n")
        self.write("phi-client-core/build/build.py", "# stand-in\n")
        self.write(".clang-tidy", "Checks: 'bugprone-*'\n")
        self.write("phi-client-core/.clang-tidy", "Checks: 'bugprone-*'\n")
        self.write("client/a.cc", "int a = 1;\n")
        self.write("README.md", "Plain ASCII.\n")
        self.write("i18n/en/demo.json", '{"demo.text": "Text"}\n')
        self.write("ui/src/demo.ts", "t('demo.text');\n")
        self.write("datacore/README.md", "Shared code.\n")
        self.scripts(self.SCRIPTS)
        os.makedirs(os.path.join(self.dir, "ui", "node_modules"))
        subprocess.run(["git", "init", "-q", self.dir], check=True)
        self.add()

    def scripts(self, scripts):
        self.write("ui/package.json", json.dumps({"scripts": scripts}))

    def add(self):
        subprocess.run(["git", "-C", self.dir, "add", "-A"], check=True)

    def check(self, clang_format=CLANG_FORMAT):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(out):
            failed = build_client.check_fast(self.dir, clang_format)
        return failed, out.getvalue()


@unittest.skipUnless(CLANG_FORMAT and shutil.which("npm"), NEEDS_CLANG_FORMAT)
class FastCheckTest(CheckRepoTest):
    """--check-fast."""

    def test_clean_tree_passes_quietly(self):
        self.assertEqual(([], ""), self.check())

    def test_unformatted_cpp_fails_naming_file_and_fix(self):
        self.write("client/b.h", "int  b = 2;\n")
        self.add()
        failed, out = self.check()
        self.assertEqual(["clang-format"], failed)
        self.assertIn("client/b.h:1:", out)
        self.assertIn(CLANG_FORMAT + " -i", out)

    def test_non_ascii_fails_naming_file_line_and_character(self):
        self.write("README.md", "Plain ASCII.\nNot \u2014 this.\n")
        failed, out = self.check()
        self.assertEqual(["ascii"], failed)
        self.assertIn("README.md:2:5: non-ASCII character U+2014", out)
        self.assertIn("replace", out)

    def test_a_catalog_key_used_nowhere_fails_naming_file_and_key(self):
        self.write("i18n/en/demo.json",
                   '{"demo.text": "Text", "demo.unused": "Unused"}\n')
        failed, out = self.check()
        self.assertEqual(["i18n"], failed)
        self.assertIn("i18n/en/demo.json: demo.unused: used nowhere", out)
        self.assertIn("i18n/README.md", out)

    def test_a_datacore_include_of_the_client_fails_naming_file_and_rule(
            self):
        self.write("datacore/a.h", '#include "client/x.h"\n')
        self.add()
        failed, out = self.check()
        self.assertEqual(["datacore-includes"], failed)
        self.assertIn('datacore/a.h:1: #include "client/x.h"', out)
        self.assertIn("datacore/README.md", out)

    def test_missing_clang_format_fails_and_the_rest_still_run(self):
        missing = os.path.join(self.dir, "no-framework", "clang-format")
        self.write("README.md", "Not \u2014 this.\n")
        failed, out = self.check(missing)
        self.assertEqual(["clang-format", "ascii"], failed)
        self.assertIn(missing, out)
        self.assertIn("gclient sync", out)

    def test_a_clang_format_that_cannot_run_fails_and_the_rest_still_run(
            self):
        broken = self.write("no-exec/clang-format", "")  # Not executable.
        self.write("README.md", "Not \u2014 this.\n")
        failed, out = self.check(broken)
        self.assertEqual(["clang-format", "ascii"], failed)
        self.assertIn(broken, out)

    def test_each_page_tool_failure_is_named_with_its_output(self):
        for script, item in (("typecheck", "typecheck"), ("lint", "eslint"),
                             ("lint:css", "stylelint"),
                             ("format:check", "prettier")):
            with self.subTest(script):
                self.scripts(dict(self.SCRIPTS,
                                  **{script: "echo src/x.ts:3 bad; exit 1"}))
                failed, out = self.check()
                self.assertEqual([item], failed)
                self.assertIn("src/x.ts:3 bad", out)
                self.assertIn(item + " failed", out)

    def test_rule_file_differing_from_the_cores_fails_naming_the_file(self):
        for name in (".clang-format", ".clang-tidy"):
            with self.subTest(name):
                self.write(name, "# only here\n")
                failed, out = self.check()
                self.assertEqual(["rule-files"], failed)
                self.assertIn(name + " differs from phi-client-core/" + name,
                              out)
                self.assertIn("cp phi-client-core/" + name + " " + name, out)
                self.write(name, "BasedOnStyle: Chromium\n" if name ==
                           ".clang-format" else "Checks: 'bugprone-*'\n")

    def test_core_not_checked_out_fails_saying_how_to_check_it_out(self):
        shutil.rmtree(os.path.join(self.dir, "phi-client-core"))
        failed, out = self.check()
        self.assertEqual(["rule-files"], failed)
        self.assertIn("git submodule update --init phi-client-core", out)

    def test_page_without_node_modules_fails_saying_npm_ci(self):
        os.rmdir(os.path.join(self.dir, "ui", "node_modules"))
        failed, out = self.check()
        self.assertEqual(["page"], failed)
        self.assertIn("npm ci", out)

    def test_without_the_optional_text_check_nothing_is_said(self):
        # A plain clone has no .claude/tools/.
        self.assertEqual(([], ""), self.check())

    def test_the_optional_text_check_runs_when_it_is_there(self):
        self.write(".claude/tools/check_public_text.py",
                   "import sys\nprint('client/a.cc:1: rule: x (why)')\n"
                   "sys.exit(1)\n")
        failed, out = self.check()
        self.assertEqual(["public-text"], failed)
        self.assertIn("client/a.cc:1: rule: x (why)", out)
        self.assertIn("public-text failed", out)

    def test_a_passing_optional_text_check_is_quiet(self):
        self.write(".claude/tools/check_public_text.py", "pass\n")
        self.assertEqual(([], ""), self.check())


# The line --check prints for each step that passed or was not run again.
STEP_STATUS = re.compile(
    r"^build-client: check: (.+): (ran|unchanged since a clean run)\n$")


def use_check_store(case, directory):
    """|case|'s check_full() runs remember clean steps in |directory|, never
    in the shared store, and leave out what they would."""
    environment = unittest.mock.patch.dict(os.environ,
                                           {"PHI_CHECK_CACHE": directory})
    environment.start()
    case.addCleanup(environment.stop)
    os.environ.pop("PHI_CHECK_ALL", None)
    os.environ.pop("PHI_TIDY_ALL", None)


class FullCheckRepoTest(CheckRepoTest):
    """--check on the repository, whose build script, script tests and
    page test script are stand-ins that log how they were run."""

    STUB = ("import os, sys\n"
            "with open(os.path.join(%r, 'ran'), 'a') as f:\n"
            "    f.write(' '.join([os.path.basename(sys.argv[0])] +\n"
            "                     sys.argv[1:]) + '\\n')\n")
    # Every tools/*_test.py runs, in name order.
    TESTS = ("a_test.py", "b_test.py")
    # The feature map's helper modules have tests of their own, run last.
    FEATURES = ".claude/skills/verify-phi-linux/features/"
    FEATURE_TESTS = ("k_helpers_test.py",)
    # Script tests of the optional directory: after the tools' own, its
    # tests' directory first, then its tools'.
    LOCAL_TESTS = (".claude/tests/tools/m_test.py",
                   ".claude/tools/c_test.py")
    # The cheap steps first, then the build, then the long steps.
    CHEAP = (["check_sh.py"] +
             list(TESTS) + [os.path.basename(t) for t in LOCAL_TESTS] +
             list(FEATURE_TESTS) + ["check_shell_test.mjs"])
    STEPS = CHEAP + ["build-client.py --arch x64", "build-client.py --test",
                     "build-client.py --sanitize", "build-client.py --tidy",
                     "test:coverage"]

    def setUp(self):
        super().setUp()
        use_check_store(self, os.path.join(self.dir, "check-store"))
        self.write("build-client.py", self.STUB % self.dir)
        self.write("tools/check_sh.py", self.STUB % self.dir)
        for test in self.TESTS:
            self.write("tools/" + test, self.STUB % self.dir)
        for test in self.LOCAL_TESTS:
            self.write(test, self.STUB % self.dir)
        # Not a test: never run.
        self.write(".claude/tools/c.py", self.STUB % self.dir)
        for test in self.FEATURE_TESTS:
            self.write(self.FEATURES + test, self.STUB % self.dir)
        self.write(self.FEATURES + "drive.py", self.STUB % self.dir)
        self.write("tools/check_shell_test.mjs",
                   "import { appendFileSync } from 'node:fs';\n"
                   "appendFileSync(%s, 'check_shell_test.mjs\\n');\n"
                   % json.dumps(os.path.join(self.dir, "ran")))
        self.scripts(dict(self.SCRIPTS,
                          **{"test:coverage": "echo test:coverage >> ../ran"}))
        self.write("ui/src/main.tsx", "export {};\n")
        self.add()

    def check(self, clang_format=CLANG_FORMAT, framework=None):
        """The failed steps and the output, without the lines that say of
        each step whether it ran (status())."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(out):
            failed = build_client.check_full(self.dir, clang_format,
                                             framework)
        lines = out.getvalue().splitlines(True)
        self.statuses = [line for line in lines if STEP_STATUS.match(line)]
        return failed, "".join(line for line in lines
                               if not STEP_STATUS.match(line))

    def status(self):
        """What the last check() said of each step: {name: state}."""
        return dict(STEP_STATUS.match(line).groups()
                    for line in self.statuses)

    def ran(self):
        with open(os.path.join(self.dir, "ran")) as f:
            return f.read().splitlines()


@unittest.skipUnless(CLANG_FORMAT and shutil.which("npm"), NEEDS_CLANG_FORMAT)
class FullCheckTest(FullCheckRepoTest):
    """--check with the framework's source."""

    def test_clean_tree_runs_every_step_quietly(self):
        self.assertEqual(([], ""), self.check())
        self.assertEqual(self.STEPS, self.ran())

    def test_failed_step_is_named_with_its_output_and_the_rest_run(self):
        self.write("tools/a_test.py",
                   self.STUB % self.dir +
                   "print('FAIL: test_bad (x.py:3)')\nsys.exit(1)\n")
        failed, out = self.check()
        self.assertEqual(["a_test.py"], failed)
        self.assertIn("FAIL: test_bad (x.py:3)", out)
        self.assertIn("check: a_test.py failed; fix", out)
        self.assertEqual(self.STEPS, self.ran())

    def remove(self, path):
        shutil.rmtree(os.path.join(self.dir, path))
        self.add()

    def test_without_the_optional_directory_its_tests_are_left_out_quietly(
            self):
        # Without .claude/ the check passes without naming it.
        self.remove(".claude")
        self.assertEqual(([], ""), self.check())
        left_out = ([os.path.basename(t) for t in self.LOCAL_TESTS] +
                    list(self.FEATURE_TESTS))
        self.assertEqual([s for s in self.STEPS if s not in left_out],
                         self.ran())

    def test_without_client_sources_the_build_steps_are_skipped_by_name(
            self):
        self.remove("client")
        failed, out = self.check()
        self.assertEqual([], failed)
        self.assertEqual(
            "build-client: check: no client sources yet (client/*.cc); "
            "skipped: x64 library, unit tests, sanitizer unit tests, "
            "clang-tidy\n", out)
        self.assertEqual(self.CHEAP + ["test:coverage"], self.ran())

    def test_without_page_sources_the_page_tests_are_skipped_by_name(self):
        self.remove("ui/src")
        # Without a page no key can be used (tools/check_i18n.py).
        self.write("i18n/en/demo.json", "{}\n")
        failed, out = self.check()
        self.assertEqual([], failed)
        self.assertEqual(
            "build-client: check: no page sources yet (ui/src); "
            "skipped: page tests\n", out)
        self.assertEqual(self.STEPS[:-1], self.ran())

    def test_clang_tidy_findings_fail_the_check(self):
        self.write("build-client.py",
                   self.STUB % self.dir +
                   "if '--tidy' in sys.argv:\n"
                   "    print('a.cc:3:7: error: bugprone-use-after-move')\n"
                   "    sys.exit(1)\n")
        failed, out = self.check()
        self.assertEqual(["clang-tidy"], failed)
        self.assertIn("a.cc:3:7: error: bugprone-use-after-move", out)
        self.assertIn("check: clang-tidy failed; fix", out)
        self.assertEqual(self.STEPS, self.ran())

    def test_a_passing_clang_tidy_step_shows_its_own_lines(self):
        self.write("build-client.py",
                   self.STUB % self.dir +
                   "if '--tidy' in sys.argv:\n"
                   "    print('source ok')\n"
                   "    print('build-client: tidy: 9 of 378 units run')\n")
        self.assertEqual(([], "build-client: tidy: 9 of 378 units run\n"),
                         self.check())

    def test_shellcheck_findings_fail_the_check(self):
        self.write("tools/check_sh.py",
                   self.STUB % self.dir +
                   "print('tools/a.sh:2:6: warning: SC2086')\nsys.exit(1)\n")
        failed, out = self.check()
        self.assertEqual(["shellcheck"], failed)
        self.assertIn("tools/a.sh:2:6: warning: SC2086", out)
        self.assertIn("check: shellcheck failed; fix", out)
        self.assertEqual(self.STEPS, self.ran())

    def test_fast_check_failures_are_reported_and_the_steps_still_run(self):
        self.write("README.md", "Not \u2014 this.\n")
        self.scripts(dict(self.SCRIPTS, **{
            "test:coverage": "echo src/bridge 80% below 90%; exit 1"}))
        failed, out = self.check()
        self.assertEqual(["ascii", "page tests"], failed)
        self.assertIn("src/bridge 80% below 90%", out)
        self.assertEqual(self.STEPS[:-1], self.ran())


def git_repo(directory):
    """Makes |directory| a git repository holding everything in it."""
    subprocess.run(["git", "init", "-q", directory], check=True)
    subprocess.run(["git", "-C", directory, "add", "-A"], check=True)
    subprocess.run(["git", "-C", directory, "-c", "user.name=t", "-c",
                    "user.email=t@example.com", "commit", "-q", "-m", "a"],
                   check=True)


def stand_in_framework(directory, kind="checkout", commit="f00d"):
    """A framework as check_full() reads it for the unit tests' key: its
    interface headers and googletest under |directory|."""
    headers = os.path.join(directory, "api")
    os.makedirs(headers, exist_ok=True)
    with open(os.path.join(headers, "phi_framework_api.h"), "w") as f:
        f.write("// version 1\n")
    return types.SimpleNamespace(
        kind=kind, channel=build_client.default_channel(kind),
        paths=[headers], tools=[], facts=["framework commit " + commit])


class StepKeyTest(TempDirTest):
    """step_key(): a digest of the files under a step's input roots as the
    working tree has them, of its tools' versions, its command line, the
    environment it reads and its facts."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        self.write("repo/client/a.cc", "int a = 1;\n")
        self.write("repo/client/test/a_unittest.cc", "// test\n")
        self.write("repo/tools/gen.py", "# a tool\n")
        self.write("repo/tools/other_test.py", "# another step's test\n")
        self.write("repo/README.md", "Not an input.\n")
        self.write("repo/.gitignore", "/out/\n/.claude/\n")
        self.write("repo/out/a.o", "built\n")
        git_repo(self.repo)
        # A submodule-like checkout and an ignored directory that is a
        # repository of its own: their files count as theirs.
        self.write("repo/core/core.h", "// core\n")
        git_repo(os.path.join(self.repo, "core"))
        self.write("repo/.claude/tests/client/b_unittest.cc", "// b\n")
        git_repo(os.path.join(self.repo, ".claude"))
        self.version = self.write("version", "tool 1.0\n")

    def step(self, repo=None, **inputs):
        repo = repo or self.repo
        fields = dict(roots=["client", "tools", "core", ".claude/tests/client"],
                      skip=re.compile(r"^tools/[^/]*_test\.py$"), paths=[],
                      tools=[["cat", self.version]], env=["PHI_X"], facts=[])
        fields.update(inputs)
        return build_client.Step(
            "unit tests", [sys.executable, os.path.join(repo, "build-client.py"),
                           "--test"], repo, "fix",
            build_client.Inputs(**fields), build_client.LONG)

    def key(self, repo=None, **inputs):
        return build_client.step_key(repo or self.repo,
                                     self.step(repo, **inputs))

    def test_a_change_under_each_root_changes_the_key(self):
        for name in ("client/a.cc", "client/test/a_unittest.cc",
                     "tools/gen.py", "core/core.h",
                     ".claude/tests/client/b_unittest.cc"):
            with self.subTest(name):
                before = self.key()
                self.assertIsNotNone(before)
                self.write("repo/" + name, "// edited, not committed\n")
                self.assertNotEqual(before, self.key())

    def test_a_new_or_removed_file_under_a_root_changes_the_key(self):
        before = self.key()
        self.write("repo/client/new.cc", "")  # Untracked.
        added = self.key()
        self.assertNotEqual(before, added)
        os.remove(os.path.join(self.repo, "client/a.cc"))  # Tracked.
        self.assertNotEqual(added, self.key())

    def test_a_change_outside_the_roots_leaves_the_key(self):
        before = self.key()
        self.write("repo/README.md", "Edited.\n")
        self.write("repo/out/a.o", "rebuilt\n")  # Ignored.
        self.write("repo/tools/other_test.py", "# edited\n")  # Skipped.
        self.write("repo/docs/new.md", "New.\n")
        self.assertEqual(before, self.key())

    def test_a_named_file_counts_even_where_the_skip_rule_matches(self):
        before = self.key(roots=["tools", "tools/other_test.py"])
        self.write("repo/tools/other_test.py", "# edited\n")
        self.assertNotEqual(before, self.key(roots=["tools",
                                                    "tools/other_test.py"]))

    def test_tool_version_environment_and_facts_change_the_key(self):
        before = self.key()
        self.write("version", "tool 1.1\n")
        after_tool = self.key()
        self.assertNotEqual(before, after_tool)
        with unittest.mock.patch.dict(os.environ, {"PHI_X": "2"}):
            self.assertNotEqual(after_tool, self.key())
        self.assertNotEqual(after_tool, self.key(facts=["channel release"]))

    def test_a_variable_an_input_names_counts_and_no_other(self):
        # An input that reads PHI_NAMED_KNOB; nothing names the other one.
        self.write("repo/client/knob.cc",
                   'const char* k = getenv("PHI_NAMED_KNOB");\n')
        with unittest.mock.patch.dict(os.environ):
            os.environ.pop("PHI_NAMED_KNOB", None)
            unset = self.key()
            os.environ["PHI_NOBODY_READS_THIS"] = "a"
            self.assertEqual(unset, self.key())
            os.environ["PHI_NOBODY_READS_THIS"] = "b"
            self.assertEqual(unset, self.key())
            os.environ["PHI_NAMED_KNOB"] = "1"
            one = self.key()
            self.assertNotEqual(unset, one)
            os.environ["PHI_NAMED_KNOB"] = "2"
            self.assertNotEqual(one, self.key())

    def test_a_variable_named_in_an_outside_path_counts(self):
        self.write("framework/api.h", "// reads PHI_FRAMEWORK_KNOB\n")
        headers = os.path.join(self.dir, "framework")
        with unittest.mock.patch.dict(os.environ):
            os.environ.pop("PHI_FRAMEWORK_KNOB", None)
            before = self.key(paths=[headers])
            os.environ["PHI_FRAMEWORK_KNOB"] = "1"
            self.assertNotEqual(before, self.key(paths=[headers]))

    def test_the_checks_own_variables_are_no_input(self):
        self.write("repo/tools/gen.py",
                   "# PHI_CHECK_ALL PHI_CHECK_CACHE PHI_TIDY_ALL\n")
        with unittest.mock.patch.dict(os.environ):
            for name in ("PHI_CHECK_ALL", "PHI_CHECK_CACHE", "PHI_TIDY_ALL"):
                os.environ.pop(name, None)
            before = self.key()
            os.environ.update(PHI_CHECK_ALL="1", PHI_TIDY_ALL="1",
                              PHI_CHECK_CACHE=self.dir)
            self.assertEqual(before, self.key())

    def test_a_change_under_an_outside_path_changes_the_key(self):
        headers = os.path.join(self.dir, "framework")
        self.write("framework/api.h", "// 1\n")
        before = self.key(paths=[headers])
        self.write("framework/api.h", "// 2\n")
        self.assertNotEqual(before, self.key(paths=[headers]))

    def test_two_checkouts_with_equal_inputs_share_a_key(self):
        other = os.path.join(self.dir, "other")
        shutil.copytree(self.repo, other, symlinks=True)
        self.assertEqual(self.key(), self.key(other))

    def test_a_file_that_cannot_be_read_gives_no_key(self):
        path = os.path.join(self.repo, "client/a.cc")
        os.chmod(path, 0)
        self.addCleanup(os.chmod, path, 0o644)
        if os.access(path, os.R_OK):
            self.skipTest("runs as a user who reads every file")
        self.assertIsNone(self.key())

    def test_a_root_that_cannot_be_listed_gives_no_key(self):
        # Outside any repository: nothing says which files are inputs.
        plain = os.path.join(self.dir, "plain")
        os.makedirs(os.path.join(plain, "client"))
        self.assertIsNone(self.key(plain))


class CheckStepsKeysTest(TempDirTest):
    """The steps of check_steps() that are keyed, and their order."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        self.write("repo/client/a.cc", "int a = 1;\n")
        self.write("repo/ui/src/main.tsx", "export {};\n")
        for test in ("a_test.py", "install_test.py", "verify_test.py",
                     "verify_driver_test.py", "build_client_test.py"):
            self.write("repo/tools/" + test, "")
        self.write("repo/tools/check_sh.py", "")
        self.write("repo/tools/check_shell_test.mjs", "")
        self.write("repo/.gitignore", "node_modules/\n")

    def steps(self, framework=None):
        steps, _ = build_client.check_steps(self.repo, framework)
        return {step.name: step for step in steps}

    def test_cheap_steps_have_no_key_and_come_first(self):
        steps = self.steps(stand_in_framework(os.path.join(self.dir, "f")))
        for name in ("shellcheck", "a_test.py", "check_shell_test.mjs",
                     "x64 library", "clang-tidy"):
            self.assertIsNone(steps[name].inputs, name)
        phases = [step.phase for step in steps.values()]
        self.assertEqual(sorted(phases), phases)
        self.assertEqual(build_client.CHEAP, steps["a_test.py"].phase)
        self.assertEqual(build_client.BUILD, steps["x64 library"].phase)

    def test_slow_steps_are_keyed(self):
        steps = self.steps(stand_in_framework(os.path.join(self.dir, "f")))
        for name in ("unit tests", "sanitizer unit tests", "page tests",
                     "install_test.py", "verify_test.py",
                     "verify_driver_test.py", "build_client_test.py"):
            self.assertIsNotNone(steps[name].inputs, name)
            self.assertEqual(build_client.LONG, steps[name].phase, name)

    def test_without_a_framework_the_unit_tests_have_no_key(self):
        steps = self.steps(None)
        self.assertIsNone(steps["unit tests"].inputs)
        self.assertIsNone(steps["sanitizer unit tests"].inputs)

    def test_the_record_of_one_channel_is_not_used_for_another(self):
        git_repo(self.repo)
        f = os.path.join(self.dir, "f")
        checkout = stand_in_framework(f, "checkout")
        kit = stand_in_framework(f, "kit")
        self.assertNotEqual(checkout.channel, kit.channel)
        for name in ("unit tests", "sanitizer unit tests"):
            self.assertNotEqual(
                build_client.step_key(self.repo, self.steps(checkout)[name]),
                build_client.step_key(self.repo, self.steps(kit)[name]))

    def test_a_framework_change_changes_the_unit_tests_key(self):
        git_repo(self.repo)
        f = os.path.join(self.dir, "f")
        step = self.steps(stand_in_framework(f))["unit tests"]
        before = build_client.step_key(self.repo, step)
        self.write("f/api/phi_framework_api.h", "// version 2\n")
        self.assertNotEqual(before, build_client.step_key(self.repo, step))
        other = self.steps(stand_in_framework(f, commit="beef"))["unit tests"]
        self.assertNotEqual(build_client.step_key(self.repo, step),
                            build_client.step_key(self.repo, other))

    def test_the_build_script_test_counts_the_installed_page_packages(self):
        # It runs the page's own tools from ui/node_modules, which git
        # ignores: what npm installed counts.
        git_repo(self.repo)
        self.write("repo/ui/node_modules/.package-lock.json", "{}\n")
        step = self.steps()["build_client_test.py"]
        before = build_client.step_key(self.repo, step)
        self.write("repo/ui/node_modules/.package-lock.json", '{"a": 1}\n')
        self.assertNotEqual(before, build_client.step_key(self.repo, step))

    def test_the_installer_test_counts_the_tools_it_starts(self):
        commands = [command[0] for command in
                    self.steps()["install_test.py"].inputs.tools]
        for tool in ("bash", "curl", "wget", "tar", "sha256sum"):
            self.assertIn(tool, commands)

    def test_a_tool_test_counts_its_own_file_not_the_other_tests(self):
        git_repo(self.repo)
        step = self.steps()["install_test.py"]
        before = build_client.step_key(self.repo, step)
        self.write("repo/tools/a_test.py", "# edited\n")
        self.assertEqual(before, build_client.step_key(self.repo, step))
        self.write("repo/tools/install_test.py", "# edited\n")
        self.assertNotEqual(before, build_client.step_key(self.repo, step))


class RealUnitTestKeyTest(unittest.TestCase):
    """The unit tests' key with this repository's own roots."""

    def setUp(self):
        directory = tempfile.mkdtemp(prefix="build_client_test.")
        self.addCleanup(shutil.rmtree, directory)
        self.framework = stand_in_framework(directory)

    def key(self):
        steps, _ = build_client.check_steps(REPO_DIR, self.framework)
        step = [step for step in steps if step.name == "unit tests"][0]
        return build_client.step_key(REPO_DIR, step)

    def test_a_variable_a_client_source_reads_counts(self):
        # client/sync_gate.h names the switch that turns sync off.
        with unittest.mock.patch.dict(os.environ):
            os.environ.pop("PHI_LINUX_SYNC", None)
            before = self.key()
            os.environ["PHI_LINUX_SYNC"] = "0"
            self.assertNotEqual(before, self.key())

    def test_a_variable_nothing_names_does_not_count(self):
        with unittest.mock.patch.dict(os.environ):
            os.environ.pop("PHI_MADE_UP_TAB_LABEL", None)
            before = self.key()
            os.environ["PHI_MADE_UP_TAB_LABEL"] = "another tab"
            self.assertEqual(before, self.key())


class PageTestRootsTest(TempDirTest):
    """The page tests' key counts what a page source or test imports from
    outside the page: a file read and not keyed would let a change pass
    unseen."""

    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.dir, "repo")
        self.write("repo/client/a.cc", "int a = 1;\n")
        self.write("repo/client/names.h", "// names\n")
        self.write("repo/client/other.h", "// other\n")
        self.write("repo/docs/x.md", "Not read.\n")
        self.write("repo/ui/src/main.tsx", "export {};\n")
        self.write("repo/ui/src/app/names.test.ts",
                   "import header from '../../../client/names.h?raw';\n"
                   "const pages = import.meta.glob<string>(\n"
                   "  '../../../docs/*.md', { eager: true });\n")
        self.write("repo/.claude/tests/ui/a.test.tsx",
                   "import { a } from '../../skills/f/handles.py?raw';\n")
        self.write("repo/.claude/skills/f/handles.py", "# handles\n")
        self.write("repo/.claude/skills/f/other.py", "# not read\n")
        git_repo(self.repo)

    def key(self):
        steps, _ = build_client.check_steps(self.repo)
        page = [step for step in steps if step.name == "page tests"][0]
        return build_client.step_key(self.repo, page)

    def test_imports_from_outside_the_page_count(self):
        for name in ("client/names.h", "docs/x.md",
                     ".claude/skills/f/handles.py"):
            with self.subTest(name):
                before = self.key()
                self.write("repo/" + name, "// edited\n")
                self.assertNotEqual(before, self.key())

    def test_files_not_imported_do_not_count(self):
        before = self.key()
        self.write("repo/client/other.h", "// edited\n")
        self.write("repo/.claude/skills/f/other.py", "# edited\n")
        self.assertEqual(before, self.key())


@unittest.skipUnless(CLANG_FORMAT and shutil.which("npm"), NEEDS_CLANG_FORMAT)
class CheckLeavesUnchangedStepsTest(FullCheckRepoTest):
    """--check does not run again a keyed step of which a clean run with the
    same key is recorded."""

    def setUp(self):
        super().setUp()
        # A slow tool test, keyed by its name; then a commit, so that the
        # stand-ins' runs change nothing the keys read.
        self.write("tools/install_test.py", self.STUB % self.dir)
        self.write("tools/install.sh", "# the installer\n")
        self.add()
        subprocess.run(["git", "-C", self.dir, "-c", "user.name=t", "-c",
                        "user.email=t@example.com", "commit", "-q", "-m",
                        "a"], check=True)
        self.framework = stand_in_framework(os.path.join(self.dir,
                                                         "framework"))

    def check_again(self, **environment):
        os.remove(os.path.join(self.dir, "ran"))
        with unittest.mock.patch.dict(os.environ, environment):
            return self.check(framework=self.framework)

    KEYED = ["build-client.py --test", "build-client.py --sanitize",
             "test:coverage", "install_test.py"]
    KEYED_NAMES = ["unit tests", "sanitizer unit tests", "page tests",
                   "install_test.py"]

    def test_a_second_clean_run_leaves_the_keyed_steps_unrun(self):
        self.assertEqual(([], ""), self.check(framework=self.framework))
        self.assertTrue(set(self.KEYED) <= set(self.ran()))
        self.assertEqual({"ran"}, set(self.status().values()))
        self.assertEqual(([], ""), self.check_again())
        self.assertEqual([s for s in self.ran() if s in self.KEYED], [])
        # The others run as before.
        self.assertIn("build-client.py --tidy", self.ran())
        self.assertIn("a_test.py", self.ran())
        for name in self.KEYED_NAMES:
            self.assertEqual("unchanged since a clean run",
                             self.status()[name], name)
        self.assertEqual("ran", self.status()["clang-tidy"])

    def test_a_variable_nothing_reads_does_not_run_a_step_again(self):
        self.check(framework=self.framework)
        self.check_again(PHI_MADE_UP_TAB_LABEL="another tab")
        for name in self.KEYED_NAMES:
            self.assertEqual("unchanged since a clean run",
                             self.status()[name], name)

    def test_a_change_under_a_root_runs_that_step_again(self):
        self.check(framework=self.framework)
        self.write("ui/src/main.tsx", "export const a = 1;\n")  # Not added.
        self.check_again()
        self.assertIn("test:coverage", self.ran())
        self.assertNotIn("install_test.py", self.ran())
        self.write("tools/install.sh", "# changed\n")
        self.check_again()
        self.assertIn("install_test.py", self.ran())

    def test_a_failed_step_writes_no_record(self):
        # Fails while a file outside its roots is there.
        self.scripts(dict(self.SCRIPTS, **{
            "test:coverage":
                "echo test:coverage >> ../ran; test ! -e ../planted-failure"}))
        self.add()
        self.write("planted-failure", "")
        failed, _ = self.check(framework=self.framework)
        self.assertEqual(["page tests"], failed)
        os.remove(os.path.join(self.dir, "planted-failure"))
        self.assertEqual(([], ""), self.check_again())
        self.assertIn("test:coverage", self.ran())

    def test_an_interrupted_step_writes_no_record(self):
        # Killed by a signal while a file outside its roots is there.
        flag = os.path.join(self.dir, "interrupt-install")
        self.write("tools/install_test.py", self.STUB % self.dir +
                   "import signal\n"
                   "if os.path.exists(%r):\n"
                   "    os.kill(os.getpid(), signal.SIGINT)\n" % flag)
        self.add()
        self.write("interrupt-install", "")
        failed, _ = self.check(framework=self.framework)
        self.assertEqual(["install_test.py"], failed)
        os.remove(flag)
        self.check_again()
        self.assertIn("install_test.py", self.ran())

    def test_the_fast_check_says_that_it_ran(self):
        self.check(framework=self.framework)
        self.assertEqual("ran", self.status()["fast check"])

    def test_a_step_whose_inputs_changed_while_it_ran_writes_no_record(self):
        self.scripts(dict(self.SCRIPTS, **{
            "test:coverage": "echo test:coverage >> ../ran; "
                             "echo // more >> src/main.tsx"}))
        self.add()
        self.check(framework=self.framework)
        self.check_again()
        self.assertIn("test:coverage", self.ran())

    def test_check_all_runs_every_step_and_every_unit(self):
        self.write("build-client.py",
                   self.STUB % self.dir +
                   "if '--tidy' in sys.argv:\n"
                   "    print('build-client: tidy: all=%s' %\n"
                   "          os.environ.get('PHI_TIDY_ALL'))\n")
        self.add()
        self.check(framework=self.framework)
        failed, out = self.check_again(PHI_CHECK_ALL="1")
        self.assertEqual([], failed)
        self.assertEqual(self.STEPS[:len(self.CHEAP)], self.ran()[
            :len(self.CHEAP)])
        self.assertTrue(set(self.KEYED) <= set(self.ran()))
        self.assertIn("build-client: tidy: all=1\n", out)
        self.assertEqual({"ran"}, set(self.status().values()))

    def test_check_all_must_be_1_or_unset(self):
        with unittest.mock.patch.dict(os.environ, {"PHI_CHECK_ALL": "yes"}):
            with self.assertRaises(SystemExit):
                self.check(framework=self.framework)

    def test_a_recorded_step_that_fails_under_check_all_loses_its_record(self):
        # The stand-in fails while a file outside its roots is there: what a
        # flaky test or a tool the key does not name looks like.
        flag = os.path.join(self.dir, "fail-install")
        self.write("tools/install_test.py", self.STUB % self.dir +
                   "if os.path.exists(%r):\n    sys.exit(1)\n" % flag)
        self.add()
        self.check(framework=self.framework)
        self.write("fail-install", "")
        failed, out = self.check_again(PHI_CHECK_ALL="1")
        self.assertEqual(["install_test.py"], failed)
        self.assertIn("install_test.py failed although a clean run with the "
                      "same inputs is recorded; record removed", out)
        os.remove(flag)
        self.check_again()
        self.assertIn("install_test.py", self.ran())

    def test_the_record_file_says_of_each_step_whether_it_ran(self):
        self.check(framework=self.framework)
        self.check_again()
        record = os.path.join(self.dir, "out", "check-record.txt")
        with open(record) as f:
            lines = f.read().splitlines()
        head = subprocess.run(["git", "-C", self.dir, "rev-parse", "HEAD"],
                              capture_output=True, text=True).stdout.strip()
        last = lines[-len(self.STEPS):]
        self.assertIn("%s check step: page tests: unchanged since a clean "
                      "run" % head, last)
        self.assertTrue(any(line.startswith(
            "%s check step: clang-tidy: ran in " % head) for line in last),
            last)
        for line in lines:
            # Words of the file's other lines: the result of a whole check,
            # and a check that could not run a part.
            self.assertNotIn(" check rc=", line)
            self.assertNotIn("left out", line)
            self.assertNotIn("partial", line)


@unittest.skipUnless(shutil.which("npm"), "needs npm")
class WithoutTheSourceFastCheckTest(CheckRepoTest):
    """--check-fast in a plain clone: no clang-format to run."""

    LEFT_OUT = "build-client: check-fast: left out: clang-format %s\n" % (
        NEEDS_SOURCE)

    def test_clang_format_is_left_out_in_one_line_and_the_rest_passes(self):
        self.assertEqual(([], self.LEFT_OUT), self.check(None))

    def test_unformatted_cpp_is_not_looked_at(self):
        self.write("client/b.h", "int  b = 2;\n")
        self.add()
        self.assertEqual(([], self.LEFT_OUT), self.check(None))

    def test_the_other_items_still_fail(self):
        self.write("README.md", "Plain ASCII.\nNot \u2014 this.\n")
        failed, out = self.check(None)
        self.assertEqual(["ascii"], failed)
        self.assertIn("README.md:2:5: non-ASCII character U+2014", out)
        self.assertTrue(out.startswith(self.LEFT_OUT), out)


@unittest.skipUnless(shutil.which("npm") and shutil.which("node"),
                     "needs npm and node")
class WithoutTheSourceFullCheckTest(FullCheckRepoTest):
    """--check in a plain clone: clang-format and clang-tidy are left out,
    every other step runs, and the check says it was partial."""

    LEFT_OUT = ("build-client: check-fast: left out: clang-format %s\n"
                "build-client: check: left out: clang-tidy %s\n" % (
                    NEEDS_SOURCE, NEEDS_SOURCE))
    PARTIAL = ("build-client: check: partial: clang-format and clang-tidy "
               "did not run\n")

    def test_every_other_step_runs_and_the_check_says_it_was_partial(self):
        self.assertEqual(([], self.LEFT_OUT + self.PARTIAL), self.check(None))
        self.assertEqual([s for s in self.STEPS
                          if s != "build-client.py --tidy"], self.ran())

    def test_a_failed_step_still_fails_the_partial_check(self):
        self.write("tools/a_test.py",
                   self.STUB % self.dir +
                   "print('FAIL: test_bad (x.py:3)')\nsys.exit(1)\n")
        failed, out = self.check(None)
        self.assertEqual(["a_test.py"], failed)
        self.assertIn("check: a_test.py failed; fix", out)
        self.assertTrue(out.startswith(self.LEFT_OUT), out)
        self.assertTrue(out.endswith(self.PARTIAL), out)

    def test_without_client_sources_only_clang_format_is_left_out(self):
        # No source, no clang-tidy step to leave out: it is skipped as
        # before, by name.
        shutil.rmtree(os.path.join(self.dir, "client"))
        self.add()
        failed, out = self.check(None)
        self.assertEqual([], failed)
        self.assertEqual(
            "build-client: check-fast: left out: clang-format %s\n"
            "build-client: check: no client sources yet (client/*.cc); "
            "skipped: x64 library, unit tests, sanitizer unit tests, "
            "clang-tidy\n"
            "build-client: check: partial: clang-format did not run\n" %
            NEEDS_SOURCE, out)


class CheckEntryTest(TempDirTest):
    """main() for --check-fast and --check: the framework's clang-format
    with the checkout, none in a plain clone (no checkout description), and
    the refusal as before when a description names a checkout that is not
    there."""

    def run_main(self, option, src):
        """main() with a lock whose checkout description names |src|, or
        with no description when |src| is None; the calls of the check."""
        calls = []

        def check(repo, clang_format, *framework):
            calls.append((repo, clang_format))
            return []

        lock = kit_lock(os.path.join(self.dir, "framework.lock"), src)
        function = "check_full" if option == "--check" else "check_fast"
        with unittest.mock.patch.object(build_client, function, check), \
                unittest.mock.patch.object(build_client, "LOCK", lock), \
                unittest.mock.patch.object(framework_base, "LOCK", lock), \
                unittest.mock.patch.dict(os.environ), \
                unittest.mock.patch.object(sys, "argv",
                                           ["build-client.py", option]):
            os.environ.pop(framework_base.CHECKOUT_ENV, None)
            build_client.main()
        return calls

    def test_with_the_checkout_its_clang_format_is_used(self):
        src = os.path.join(self.dir, "src")
        os.makedirs(src)
        for option in ("--check-fast", "--check"):
            with self.subTest(option):
                self.assertEqual(
                    [(build_client.REPO_DIR,
                      build_client.clang_format_path(src))],
                    self.run_main(option, src))

    def test_in_a_plain_clone_the_check_runs_without_clang_format(self):
        for option in ("--check-fast", "--check"):
            with self.subTest(option):
                self.assertEqual([(build_client.REPO_DIR, None)],
                                 self.run_main(option, None))

    def test_a_described_checkout_that_is_not_there_is_refused(self):
        for option in ("--check-fast", "--check"):
            with self.subTest(option):
                with self.assertRaises(SystemExit) as raised:
                    self.run_main(option, os.path.join(self.dir, "none"))
                self.assertEqual(
                    "build-client: %s %s" % (option, NEEDS_SOURCE),
                    str(raised.exception))


UI_DIR = os.path.join(REPO_DIR, "ui")
# A function with four branches, and a test that takes one of them.
PARSE_TS = ("export function parse(value: unknown): string {\n"
            "  if (typeof value === 'string') {\n"
            "    return value;\n"
            "  }\n"
            "  if (typeof value === 'number') {\n"
            "    return String(value);\n"
            "  }\n"
            "  return '';\n"
            "}\n")
PARSE_TEST_TS = ("import { expect, test } from 'vitest';\n"
                 "import { parse } from './parse';\n"
                 "\n"
                 "test('a string passes', () => {\n"
                 "  expect(parse('a')).toBe('a');\n"
                 "});\n")
PARSE_FULL_TEST_TS = (PARSE_TEST_TS +
                      "\n"
                      "test('the rest', () => {\n"
                      "  expect(parse(1)).toBe('1');\n"
                      "  expect(parse(null)).toBe('');\n"
                      "});\n")


@unittest.skipUnless(os.path.isdir(os.path.join(UI_DIR, "node_modules"))
                     and shutil.which("npm"),
                     "needs npm and ui/node_modules (npm ci in ui/)")
class PageConfigTest(TempDirTest):
    """The page's own configuration (ui/package.json, stylelint.config.js,
    vite.config.ts) with the installed tools, on page sources in a
    temporary directory."""

    def setUp(self):
        super().setUp()
        for name in ("package.json", "tsconfig.json", "stylelint.config.js",
                     "vite.config.ts", "vitest.setup.ts"):
            shutil.copy(os.path.join(UI_DIR, name), self.dir)
        os.symlink(os.path.join(UI_DIR, "node_modules"),
                   os.path.join(self.dir, "node_modules"))

    def npm_run(self, script):
        result = subprocess.run(["npm", "run", "--silent", script],
                                cwd=self.dir, capture_output=True, text=True)
        return result.returncode, result.stdout + result.stderr

    def test_stylelint_passes_quietly_without_any_css(self):
        self.assertEqual((0, ""), self.npm_run("lint:css"))

    def test_stylelint_fails_on_an_unknown_property(self):
        self.write("src/app/shell.css", "a {\n  colr: red;\n}\n")
        status, out = self.npm_run("lint:css")
        self.assertNotEqual(0, status)
        self.assertIn("src/app/shell.css", out)
        self.assertIn("property-no-unknown", out)

    def test_stylelint_is_part_of_npm_run_check(self):
        with open(os.path.join(UI_DIR, "package.json")) as f:
            self.assertIn("npm run lint:css", json.load(f)["scripts"]["check"])

    def test_bridge_below_the_coverage_threshold_fails(self):
        self.write("src/bridge/parse.ts", PARSE_TS)
        self.write("src/bridge/parse.test.ts", PARSE_TEST_TS)
        status, out = self.npm_run("test:coverage")
        self.assertNotEqual(0, status)
        self.assertIn('ERROR: Coverage for lines (40%) does not meet '
                      '"src/bridge/**" threshold (90%)', out)
        self.assertIn('ERROR: Coverage for branches (25%) does not meet '
                      '"src/bridge/**" threshold (85%)', out)

    def test_untested_bridge_file_counts_against_the_threshold(self):
        self.write("src/bridge/parse.ts", PARSE_TS)
        self.write("src/bridge/parse.test.ts", PARSE_FULL_TEST_TS)
        self.write("src/bridge/other.ts", PARSE_TS)
        status, out = self.npm_run("test:coverage")
        self.assertNotEqual(0, status)
        self.assertIn('does not meet "src/bridge/**" threshold', out)

    def test_covered_bridge_passes_and_other_code_is_only_reported(self):
        self.write("src/bridge/parse.ts", PARSE_TS)
        self.write("src/bridge/parse.test.ts", PARSE_FULL_TEST_TS)
        self.write("src/app/parse.ts", PARSE_TS)
        self.write("src/app/parse.test.ts", PARSE_TEST_TS)
        status, out = self.npm_run("test:coverage")
        self.assertEqual(0, status, out)
        self.assertNotIn("ERROR", out)


class EmptyTreeTest(TempDirTest):
    """The script in a repository that has the tools and no client sources
    yet: there is nothing to build, and no framework is needed to say so."""

    def setUp(self):
        super().setUp()
        shutil.copy(os.path.join(REPO_DIR, "build-client.py"), self.dir)
        os.makedirs(os.path.join(self.dir, "tools"))
        for module in ("framework_base.py", "check_library.py",
                       "library_channel.py", "core_build.py",
                       "build_number.py", "framework_version.py",
                       "datacore_build.py"):
            shutil.copy(os.path.join(REPO_DIR, "tools", module),
                        os.path.join(self.dir, "tools"))

    def run_script(self, *args):
        return subprocess.run(
            [sys.executable, "-B", os.path.join(self.dir, "build-client.py")]
            + list(args), capture_output=True, text=True)

    def test_each_mode_says_there_is_nothing_to_do_and_passes(self):
        for args, what in (([], "nothing to build"),
                           (["--arch", "arm64"], "nothing to build"),
                           (["--skip-ui"], "nothing to build"),
                           (["--check-shell"], "nothing to build or check"),
                           (["--test"], "nothing to test"),
                           (["--sanitize"], "nothing to test"),
                           (["--tidy"], "nothing to tidy")):
            with self.subTest(args=args):
                result = self.run_script(*args)
                self.assertEqual("", result.stderr)
                self.assertEqual(0, result.returncode)
                self.assertEqual(
                    "build-client: no client sources yet (client/*.cc): %s\n"
                    % what, result.stdout)
        self.assertEqual(["build-client.py", "tools"],
                         sorted(os.listdir(self.dir)))

    def test_install_fails_as_there_is_no_library_to_install(self):
        result = self.run_script("--install", self.dir)
        self.assertEqual(1, result.returncode)
        self.assertEqual(
            "build-client: no client sources yet (client/*.cc): no library "
            "to install\n", result.stderr)

    def test_sources_without_unit_tests_fail_the_test_modes(self):
        self.write("client/a.cc", "int a = 1;\n")
        for mode in ("--test", "--sanitize"):
            with self.subTest(mode):
                result = self.run_script(mode)
                self.assertEqual(1, result.returncode)
                self.assertEqual(
                    "build-client: client/ has sources but client/test has "
                    "no unit tests (*.cc)\n", result.stderr)


class ImportsDriftTest(TempDirTest):
    """The two architectures' recorded imports, on every library build."""

    def test_the_committed_lists_do_not_drift(self):
        self.assertEqual([], build_client.imports_drift())

    def test_a_library_build_fails_when_the_lists_drift(self):
        # The library path of main() with everything that needs the framework
        # or a compiler replaced; the built library passes its own checks.
        library = unittest.mock.Mock(out=self.dir, arch="x64",
                                     clang="clang++",
                                     llvm=unittest.mock.Mock(lld="ld.lld"),
                                     target_flags=[], jobs=[], core_jobs=[],
                                     vendor_jobs=[], datacore_jobs=[])
        client = unittest.mock.patch.multiple(
            build_client, REPO_DIR=self.dir,
            client_sources=lambda repo: ["a.cc"],
            has_page_sources=lambda repo: False,
            resolve_framework=lambda args: (
                unittest.mock.Mock(tidy_root=None), "head", []),
            check_core_source=unittest.mock.DEFAULT,
            plan_build=unittest.mock.Mock(
                return_value=unittest.mock.Mock(library=library)),
            compile_database=lambda plan: [],
            check_toolchain=unittest.mock.DEFAULT,
            embed_page=unittest.mock.DEFAULT,
            embed_catalog=unittest.mock.DEFAULT,
            generate_codec=unittest.mock.DEFAULT,
            compile_all=lambda jobs: [],
            datacore_archive=lambda datacore, mode: "datacore.a",
            data_core_link_roots=lambda datacore: [],
            run=unittest.mock.DEFAULT,
            check_data_core_linked=unittest.mock.DEFAULT)
        patch = unittest.mock.patch.object
        with client, \
                patch(build_client.framework_version, "flags"), \
                patch(build_client.datacore_build, "read_lock"), \
                patch(build_client.core_build, "load_core"), \
                patch(build_client.check_library, "main", return_value=0), \
                patch(build_client.check_library, "check_drift",
                      return_value=["gone is in one list only"]) as drift, \
                patch(sys, "argv", ["build-client.py", "--arch", "x64"]), \
                contextlib.redirect_stdout(io.StringIO()) as out, \
                self.assertRaises(SystemExit) as raised:
            build_client.main()
        self.assertIn("imports", str(raised.exception))
        self.assertIn("gone is in one list only", out.getvalue())
        self.assertEqual(
            [("x64", build_client.imports_path("x64")),
             ("arm64", build_client.imports_path("arm64"))],
            [side[:2] for side in drift.call_args.args])


class FilteredRunEntryTest(TempDirTest):
    """main() for --test and --sanitize, with everything that needs the
    framework or a compiler replaced: what --filter reaches."""

    def run_main(self, *args):
        """(what run_unit_tests was given as pattern, whether the core's own
        tests ran)."""
        mode = unittest.mock.Mock(out=self.dir, clang="clang++",
                                  llvm=unittest.mock.Mock(lld="ld.lld"),
                                  target_flags=[], link_flags=[], jobs=[],
                                  gtest_jobs=[], link_jobs=[], seed_jobs=[],
                                  datacore_jobs=[])
        unit, core = unittest.mock.Mock(), unittest.mock.Mock()
        with unittest.mock.patch.multiple(
                build_client, REPO_DIR=self.dir,
                client_sources=lambda repo: ["a.cc"],
                test_sources=lambda repo: ["a_test.cc"],
                resolve_framework=lambda args: (
                    unittest.mock.Mock(), "head", []),
                check_core_source=unittest.mock.DEFAULT,
                plan_build=unittest.mock.Mock(
                    return_value=unittest.mock.Mock(test=mode)),
                compile_database=lambda plan: [],
                check_toolchain=unittest.mock.DEFAULT,
                check_gtest=unittest.mock.DEFAULT,
                embed_page=unittest.mock.DEFAULT,
                embed_catalog=unittest.mock.DEFAULT,
                generate_codec=unittest.mock.DEFAULT,
                compile_all=lambda jobs: [],
                datacore_archive=lambda datacore, mode: "datacore.a",
                run=unittest.mock.DEFAULT,
                run_unit_tests=unit, run_core_tests=core), \
                unittest.mock.patch.object(build_client.datacore_build,
                                           "read_lock"), \
                unittest.mock.patch.object(build_client.core_build,
                                           "load_core"), \
                unittest.mock.patch.dict(os.environ), \
                unittest.mock.patch.object(sys, "argv",
                                           ["build-client.py", *args]), \
                contextlib.redirect_stdout(io.StringIO()):
            os.environ.pop(build_client.TEST_SHARDS_ENV, None)
            build_client.main()
        unit.assert_called_once()
        return unit.call_args.kwargs.get("pattern"), core.called

    def test_a_filtered_test_run_leaves_the_cores_own_tests_out(self):
        self.assertEqual(("A.*", False),
                         self.run_main("--test", "--filter", "A.*"))

    def test_the_sanitized_run_and_another_channel_take_the_filter(self):
        self.assertEqual(("A.*", False),
                         self.run_main("--sanitize", "--filter", "A.*"))
        self.assertEqual(("-A.*", False), self.run_main(
            "--test", "--channel", "release", "--filter=-A.*"))

    def test_without_a_filter_every_test_runs(self):
        self.assertEqual((None, True), self.run_main("--test"))


class OptionsTest(unittest.TestCase):
    """Options that would be ignored are refused before anything runs."""

    def run_script(self, *args):
        return subprocess.run(
            [sys.executable, os.path.join(REPO_DIR, "build-client.py")] +
            list(args), capture_output=True, text=True)

    def assertRefused(self, args, *words):
        result = self.run_script(*args)
        self.assertEqual(1, result.returncode, result.stderr)
        self.assertTrue(result.stderr.startswith("build-client: "),
                        result.stderr)
        for word in words:
            self.assertIn(word, result.stderr)

    def test_check_shell_refused_for_arm64(self):
        self.assertRefused(["--check-shell", "--arch", "arm64"], "x64")

    def test_check_shell_refused_on_an_arm64_host_without_arch(self):
        args = build_client.argparse.Namespace(
            arch=None, out=None, skip_ui=False, install=None, test=False,
            sanitize=False, strict_lock=False, check_fast=False, check=False,
            check_shell=True, tidy=False)
        host_arch = build_client.host_arch
        build_client.host_arch = lambda: "arm64"
        self.addCleanup(setattr, build_client, "host_arch", host_arch)
        with self.assertRaises(SystemExit) as raised:
            build_client.refuse_ignored_options(args)
        self.assertIn("x64", str(raised.exception))

    def test_check_shell_refused_with_modes_that_build_no_library(self):
        for mode in ("--test", "--sanitize", "--tidy"):
            with self.subTest(mode):
                self.assertRefused(["--check-shell", mode], mode,
                                   "--check-shell")

    def test_library_options_refused_with_modes_that_build_no_library(self):
        for mode in ("--test", "--sanitize", "--tidy"):
            for option in (["--install", "dir"], ["--skip-ui"]):
                with self.subTest(mode=mode, option=option[0]):
                    self.assertRefused([mode] + option, mode, option[0])

    def test_stamp_build_is_refused_where_no_package_library_is_built(self):
        for mode in ("--test", "--sanitize", "--tidy", "--overlay-demo",
                     "--check-fast", "--check"):
            with self.subTest(mode):
                self.assertRefused([mode, "--stamp-build", "5"], mode,
                                   "--stamp-build")

    def test_stamp_build_needs_a_number_of_one_or_more(self):
        for args in (["--stamp-build"], ["--stamp-build", "0"],
                     ["--stamp-build", "abc"], ["--stamp-build", "-4"],
                     ["--stamp-build", "07"], ["--stamp-build", ""]):
            with self.subTest(args):
                self.assertRefused(args, "--stamp-build", "build number")

    def test_modes_refused_together(self):
        for first, second in (("--test", "--sanitize"), ("--test", "--tidy"),
                              ("--sanitize", "--tidy")):
            with self.subTest(first=first, second=second):
                self.assertRefused([first, second], first, second)

    def test_check_tiers_take_no_other_option(self):
        for tier in ("--check-fast", "--check"):
            for option in (["--arch", "x64"], ["--out", "dir"], ["--tidy"],
                           ["--check-shell"], ["--test"], ["--sanitize"],
                           ["--skip-ui"], ["--install", "dir"],
                           ["--strict-lock"]):
                with self.subTest(tier=tier, option=option[0]):
                    self.assertRefused([tier] + option, tier, option[0])
        self.assertRefused(["--check", "--check-fast"], "--check",
                           "--check-fast")

    def test_a_check_refuses_a_filter_saying_why(self):
        for tier in ("--check", "--check-fast"):
            for extra in ([], ["--test"]):
                with self.subTest(tier=tier, extra=extra):
                    self.assertRefused(
                        [tier, "--filter", "A.*"] + extra, tier,
                        "a check covers the whole set of unit tests",
                        "drop --filter")

    def test_a_filter_is_refused_where_no_unit_test_runs(self):
        for args in ([], ["--tidy"], ["--check-shell"], ["--overlay-demo"],
                     ["--install", "dir"]):
            with self.subTest(args=args):
                self.assertRefused(args + ["--filter", "A.*"],
                                   "--test or --sanitize", "drop --filter")


class RunAllTest(unittest.TestCase):
    """run_all: the exit status and the output of each command, in order."""

    def test_a_left_running_child_does_not_hold_the_result(self):
        # The command's own process exits; a background process it started
        # keeps its stdout and stderr open for 30 s. The bound (10 s) is this
        # test's only proof that run_all did not wait for it.
        script = ("sleep 30 & echo \"child $!\"; echo out; echo err >&2; "
                  "exit 3")
        started = time.monotonic()
        [(status, output)] = build_client.run_all(
            [(["sh", "-c", script], None)], 1)
        elapsed = time.monotonic() - started
        child = re.search(r"^child (\d+)$", output, re.M)
        if child:
            with contextlib.suppress(ProcessLookupError):
                os.kill(int(child.group(1)), signal.SIGKILL)
        self.assertLess(elapsed, 10)
        self.assertEqual(3, status)
        self.assertIn("out\n", output)
        self.assertIn("err\n", output)

    def test_the_output_is_stdout_then_stderr(self):
        [(status, output)] = build_client.run_all(
            [(["sh", "-c", "echo 1 >&2; echo 2; echo 3 >&2"], None)], 1)
        self.assertEqual((0, "2\n1\n3\n"), (status, output))

    def test_a_command_that_cannot_start_gives_one_and_the_error(self):
        missing = os.path.join(tempfile.gettempdir(), "phi-no-such-kt33")
        [(status, output)] = build_client.run_all([([missing], None)], 1)
        self.assertEqual(1, status)
        self.assertIn(missing, output)

    def test_results_come_in_the_order_of_the_commands(self):
        with tempfile.TemporaryDirectory() as directory:
            # The first ends last; each runs in its own directory.
            commands = [(["sh", "-c", "sleep 0.3; pwd -P; exit 2"], directory),
                        (["sh", "-c", "echo second"], None)]
            self.assertEqual(
                [(2, os.path.realpath(directory) + "\n"), (0, "second\n")],
                build_client.run_all(commands, 2))


# A stand-in for the unit-test binary: googletest's listing, sharding
# variables, filter and result lines, for FAKE_TESTS tests of which one is
# disabled.
# FAKE_<what>_<shard index> makes that shard fail, crash, hang or run nothing.
FAKE_GTEST = r'''#!/usr/bin/env python3
import fnmatch, os, signal, sys, time
count = int(os.environ["FAKE_TESTS"])
pattern = os.environ.get("GTEST_FILTER", "*")
for argument in sys.argv[1:]:
    if argument.startswith("--gtest_filter="):
        pattern = argument.split("=", 1)[1]


def matches(name):
    return any(fnmatch.fnmatchcase(name, p) for p in pattern.split(":") if p)


if "--gtest_list_tests" in sys.argv:
    print("Running main() from gtest_main.cc")
    listed = range(count + int(os.environ.get("FAKE_UNRUN", "0")))
    listed = [i for i in listed if matches("Suite.T%d" % i)]
    if listed:
        print("Suite.")
        for i in listed:
            print("  T%d  # GetParam() = %d" % (i, i))
    if matches("Suite.DISABLED_Off"):
        print("  DISABLED_Off" if listed else "Suite.\n  DISABLED_Off")
    if matches("DISABLED_Suite.T0"):
        print("DISABLED_Suite.\n  T0")
    sys.exit(0)
total = int(os.environ.get("GTEST_TOTAL_SHARDS", "1"))
index = int(os.environ.get("GTEST_SHARD_INDEX", "0"))
matching = [i for i in range(count) if matches("Suite.T%d" % i)]
mine = [i for n, i in enumerate(matching) if n % total == index]
if os.environ.get("FAKE_EMPTY_%d" % index):
    mine = []
if os.environ.get("FAKE_HANG_%d" % index):
    time.sleep(60)
print("[==========] Running %d tests from 1 test suite." % len(mine))
sys.stdout.flush()
if os.environ.get("FAKE_BYTES_%d" % index):
    sys.stdout.buffer.write(b"not text: \xff\xfe\n")
    sys.stdout.flush()
if os.environ.get("FAKE_CRASH_%d" % index):
    os.kill(os.getpid(), signal.SIGSEGV)
for i in mine:
    print("[       OK ] Suite.T%d (0 ms)" % i)
    sys.stdout.flush()
    sys.stderr.write("shard %d says T%d\n" % (index, i))
    sys.stderr.flush()
print("[==========] %d test%s from 1 test suite ran. (0 ms total)" % (
    len(mine), "" if len(mine) == 1 else "s"))
sys.exit(1 if os.environ.get("FAKE_FAIL_%d" % index) else 0)
'''


class RunUnitTestsTest(TempDirTest):
    """run_unit_tests: the unit-test binary as googletest shards side by
    side, each shard's output whole and in shard order."""

    def setUp(self):
        super().setUp()
        self.binary = self.write("phi_client_tests", FAKE_GTEST)
        os.chmod(self.binary, 0o755)
        self.env = unittest.mock.patch.dict(os.environ, {"FAKE_TESTS": "7"})
        self.env.start()
        self.addCleanup(self.env.stop)

    def run_tests(self, shards, timeout=30, pattern=None):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                build_client.run_unit_tests(self.binary, shards,
                                            timeout=timeout, pattern=pattern)
            except SystemExit as exit:
                return str(exit.code), out.getvalue()
        return None, out.getvalue()

    def test_each_shard_prints_whole_in_order_then_one_total_line(self):
        failure, output = self.run_tests(3)
        self.assertIsNone(failure)
        # Shard 0 runs T0, T3, T6; shard 1 T1, T4; shard 2 T2, T5. A
        # shard's stderr stays among its own lines.
        lines = [line for line in output.splitlines()
                 if "OK ]" in line or "says" in line]
        self.assertEqual(
            ["[       OK ] Suite.T0 (0 ms)", "shard 0 says T0",
             "[       OK ] Suite.T3 (0 ms)", "shard 0 says T3",
             "[       OK ] Suite.T6 (0 ms)", "shard 0 says T6",
             "[       OK ] Suite.T1 (0 ms)", "shard 1 says T1",
             "[       OK ] Suite.T4 (0 ms)", "shard 1 says T4",
             "[       OK ] Suite.T2 (0 ms)", "shard 2 says T2",
             "[       OK ] Suite.T5 (0 ms)", "shard 2 says T5"], lines)
        self.assertRegex(output.splitlines()[-1],
                         r"^build-client: 7 tests ran in 3 shards in "
                         r"[0-9.]+ s$")

    def assertFails(self, environ, says, shards=3, timeout=30):
        with unittest.mock.patch.dict(os.environ, environ):
            failure, output = self.run_tests(shards, timeout=timeout)
        self.assertIsNotNone(failure, output)
        self.assertIn(says, failure)
        self.assertNotIn("tests ran in", output)
        return output

    def test_a_failed_shard_fails_the_run_and_its_output_is_printed(self):
        output = self.assertFails({"FAKE_FAIL_1": "1"},
                                  "shard 1 of 3 failed (exit status 1)")
        self.assertIn("shard 1 says T4", output)
        self.assertIn("shard 2 says T5", output)

    def test_output_that_is_not_text_is_printed_not_fatal(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_BYTES_1": "1"}):
            failure, output = self.run_tests(3)
        self.assertIsNone(failure)
        self.assertIn("not text: ", output)

    def test_a_crashed_shard_fails_the_run(self):
        self.assertFails({"FAKE_CRASH_2": "1"},
                         "shard 2 of 3 failed (signal SIGSEGV)")

    def test_a_hung_shard_is_killed_and_fails_the_run(self):
        started = time.monotonic()
        self.assertFails({"FAKE_HANG_0": "1"},
                         "shard 0 of 3 did not end within 1 s", timeout=1)
        self.assertLess(time.monotonic() - started, 30)

    def test_a_shard_that_ran_nothing_fails_the_run(self):
        self.assertFails({"FAKE_EMPTY_1": "1"}, "shard 1 of 3 ran no tests")

    def test_fewer_tests_than_the_binary_lists_fail_the_run(self):
        self.assertFails({"FAKE_UNRUN": "2"},
                         "the shards ran 7 tests, the binary lists 9")

    def test_one_shard_runs_the_binary_alone_without_sharding(self):
        with unittest.mock.patch.dict(os.environ, {"FAKE_EMPTY_0": "1"}):
            # Alone it is today's run: its result is its exit status, and
            # it inherits no shard variables (else shard 0 of 1 would be
            # told; FAKE_EMPTY_0 would apply either way).
            failure, _ = self.run_tests(1)
        self.assertIsNone(failure)
        with unittest.mock.patch.dict(os.environ, {"FAKE_FAIL_0": "1"}):
            failure, _ = self.run_tests(1)
        self.assertIsNotNone(failure)

    def ran(self, output):
        return sorted(re.findall(r"OK \] (Suite\.T\d+)", output))

    def test_a_pattern_runs_only_the_matching_tests_in_every_shard(self):
        failure, output = self.run_tests(3, pattern="Suite.T1:Suite.T4:"
                                         "Suite.T5:Suite.T6")
        self.assertIsNone(failure, output)
        self.assertEqual(["Suite.T1", "Suite.T4", "Suite.T5", "Suite.T6"],
                         self.ran(output))
        self.assertEqual("build-client: filtered run: 4 of 7 tests (not a "
                         "record)", output.splitlines()[-1])
        self.assertNotIn("tests ran in", output)

    def test_a_pattern_that_matches_no_test_fails_the_run(self):
        for shards in (1, 3):
            with self.subTest(shards=shards):
                failure, output = self.run_tests(shards, pattern="Other.*")
                self.assertEqual("build-client: --filter 'Other.*' matches no "
                                 "test", failure)
                self.assertEqual("", output)

    def test_an_inherited_gtest_filter_does_not_pass_for_a_whole_run(self):
        for shards in (1, 3):
            with self.subTest(shards=shards), unittest.mock.patch.dict(
                    os.environ, {"GTEST_FILTER": "Suite.T1"}):
                failure, output = self.run_tests(shards)
                self.assertEqual(
                    "build-client: GTEST_FILTER is set and would leave tests "
                    "out of a whole run; unset it, or name the tests with "
                    "--filter", failure)
                self.assertEqual("", output)

    def test_a_pattern_counts_of_all_tests_whatever_gtest_filter_says(self):
        with unittest.mock.patch.dict(os.environ,
                                      {"GTEST_FILTER": "Suite.T1"}):
            failure, output = self.run_tests(3, pattern="Suite.T2")
        self.assertIsNone(failure, output)
        self.assertEqual("build-client: filtered run: 1 of 7 tests (not a "
                         "record)", output.splitlines()[-1])

    def test_a_failed_filtered_run_still_says_it_was_filtered(self):
        for shards in (1, 3):
            with self.subTest(shards=shards), unittest.mock.patch.dict(
                    os.environ, {"FAKE_FAIL_0": "1"}):
                failure, output = self.run_tests(shards, pattern="Suite.T[0-2]")
                self.assertIsNotNone(failure, output)
                self.assertEqual("build-client: filtered run: 3 of 7 tests "
                                 "(not a record)", output.splitlines()[-1])


class TestShardsTest(unittest.TestCase):
    """test_shards: how many shards the unit tests run in."""

    def test_the_default_is_sixteen(self):
        self.assertEqual(16, build_client.test_shards({}))

    def test_the_environment_names_another_number(self):
        self.assertEqual(1, build_client.test_shards({"PHI_TEST_SHARDS": "1"}))
        self.assertEqual(40,
                         build_client.test_shards({"PHI_TEST_SHARDS": "40"}))

    def test_anything_but_a_positive_integer_is_refused(self):
        for value in ("0", "-2", "x", ""):
            with self.subTest(value=value), self.assertRaises(SystemExit):
                build_client.test_shards({"PHI_TEST_SHARDS": value})


if __name__ == "__main__":
    unittest.main()
