#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of check_library.py. Run: python3 tools/check_library_test.py

Each test links a tiny shared library with the host clang++ and runs the
checks on it; none needs the framework's checkout.
"""

import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import check_library  # noqa: E402

CLANG = shutil.which("clang++")
EXPORTS = ("PhiClientAbiVersion", "PhiClientCreateDelegate",
           "PhiClientLinuxShellAbiVersion", "PhiClientBindLinuxShell")


class LibraryTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="check_library_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def build(self, defined=EXPORTS, undefined=(), weak=(), link=()):
        """A shared library defining |defined| (default visibility), calling
        the |undefined| functions, referring weakly to |weak|, linked with
        the |link| flags."""
        lines = ['extern "C" void %s();' % name for name in undefined]
        lines += ['extern "C" void %s() __attribute__((weak));' % name
                  for name in weak]
        lines += ['extern "C" __attribute__((visibility("default"))) '
                  "void %s() {}" % name for name in defined]
        body = "".join("  %s();\n" % name for name in undefined)
        body += "".join("  if (%s) %s();\n" % (name, name) for name in weak)
        lines.append('extern "C" void use() {\n%s}' % body)
        source = os.path.join(self.dir, "lib.cc")
        with open(source, "w") as f:
            f.write("\n".join(lines) + "\n")
        library = os.path.join(self.dir, "lib.so")
        subprocess.run([CLANG, "-shared", "-nostdlib", "-fPIC",
                        "-fvisibility=hidden", source, "-o", library, *link],
                       check=True)
        return library

    def imports(self, text):
        path = os.path.join(self.dir, "imports.txt")
        with open(path, "w") as f:
            f.write(text)
        return path

    def check(self, library, imports, needed=(), exports=EXPORTS):
        return check_library.check(library, imports, exports, needed)


class ExportsTest(LibraryTest):
    def test_the_expected_exports_are_the_four_loader_entry_points(self):
        # phi_framework_api.h (shared) and phi_linux_shell_api.h (Linux).
        self.assertEqual(set(EXPORTS), set(check_library.EXPORTS))

    def test_a_library_with_only_the_shared_two_fails_naming_the_shell_two(
            self):
        problems = self.check(self.build(EXPORTS[:2]), self.imports(""),
                              exports=check_library.EXPORTS)
        self.assertEqual(1, len(problems))
        self.assertIn("PhiClientBindLinuxShell", problems[0])

    def test_exactly_the_entry_points_pass(self):
        self.assertEqual([], self.check(self.build(), self.imports("")))

    def test_an_extra_export_fails_naming_it(self):
        problems = self.check(self.build(EXPORTS + ("Leaked",)),
                              self.imports(""))
        self.assertEqual(1, len(problems))
        self.assertIn("exports", problems[0])
        self.assertIn("Leaked", problems[0])

    def test_a_missing_export_fails_naming_it(self):
        problems = self.check(self.build(EXPORTS[1:]), self.imports(""))
        self.assertEqual(1, len(problems))
        self.assertIn("PhiClientAbiVersion", problems[0])


class NeededTest(LibraryTest):
    def test_a_library_outside_the_allowed_set_fails_naming_it(self):
        library = self.build(link=["-Wl,--no-as-needed", "-lm"])
        problems = self.check(library, self.imports(""),
                              needed=("libc.so.6",))
        self.assertEqual(1, len(problems))
        self.assertIn("needed", problems[0])
        self.assertIn("libm.so.6", problems[0])

    def test_allowed_libraries_pass(self):
        library = self.build(link=["-Wl,--no-as-needed", "-lm"])
        self.assertEqual([], self.check(library, self.imports(""),
                                        needed=("libm.so.6",)))


class ImportsTest(LibraryTest):
    def test_a_recorded_import_passes(self):
        library = self.build(undefined=["helper"])
        self.assertEqual([], self.check(
            library, self.imports("helper system\n")))

    def test_an_import_not_on_the_list_fails_naming_it(self):
        library = self.build(undefined=["helper", "sneaked_in"])
        problems = self.check(library, self.imports("helper system\n"))
        self.assertEqual(1, len(problems))
        self.assertIn("imports", problems[0])
        self.assertIn("sneaked_in", problems[0])
        self.assertIn("--update-imports", problems[0])

    def test_a_listed_name_the_library_no_longer_imports_fails(self):
        library = self.build()
        problems = self.check(library, self.imports("gone system\n"))
        self.assertEqual(1, len(problems))
        self.assertIn("gone", problems[0])

    def test_weak_imports_are_imports_too(self):
        library = self.build(weak=["optional_hook"])
        self.assertEqual([], self.check(
            library, self.imports("optional_hook weak\n")))
        problems = self.check(library, self.imports(""))
        self.assertIn("optional_hook", problems[0])

    def test_a_chromium_import_without_a_reason_is_refused(self):
        library = self.build(undefined=["malloc_like"])
        problems = self.check(library, self.imports("malloc_like chromium\n"))
        self.assertEqual(1, len(problems))
        self.assertIn("malloc_like", problems[0])
        self.assertIn("reason", problems[0])

    def test_a_chromium_import_with_a_reason_passes(self):
        library = self.build(undefined=["malloc_like"])
        self.assertEqual([], self.check(library, self.imports(
            "malloc_like chromium the allocator shim replaces it\n")))

    def test_an_unclassified_or_unknown_kind_is_refused(self):
        library = self.build(undefined=["a", "b"])
        problems = self.check(library, self.imports("a new\nb whatever\n"))
        self.assertEqual(1, len(problems))
        self.assertIn("a", problems[0])
        self.assertIn("b", problems[0])

    def test_comments_and_blank_lines_are_ignored(self):
        library = self.build(undefined=["helper"])
        self.assertEqual([], self.check(
            library, self.imports("# why\n\nhelper system\n")))

    def test_the_problems_of_every_rule_are_reported_together(self):
        library = self.build(EXPORTS + ("Leaked",), undefined=["x"],
                             link=["-Wl,--no-as-needed", "-lm"])
        problems = self.check(library, self.imports(""))
        self.assertEqual(3, len(problems))


class UpdateTest(LibraryTest):
    def test_update_keeps_known_lines_adds_new_ones_and_drops_stale_ones(
            self):
        library = self.build(undefined=["kept", "added"])
        path = self.imports("# header\nkept chromium because of reasons\n"
                            "stale system\n")
        check_library.update_imports(library, path)
        with open(path) as f:
            text = f.read()
        self.assertIn("# header\n", text)
        self.assertIn("kept chromium because of reasons\n", text)
        self.assertIn("added new\n", text)
        self.assertNotIn("stale", text)

    def test_an_updated_list_still_fails_until_the_new_line_is_classified(
            self):
        library = self.build(undefined=["added"])
        path = self.imports("")
        check_library.update_imports(library, path)
        self.assertEqual(1, len(self.check(library, path)))


class DriftTest(LibraryTest):
    """check_drift(): the two architectures' lists against each other."""

    def lists(self, x64, arm64, x64_only=(), arm64_only=()):
        paths = []
        for arch, text in (("x64", x64), ("arm64", arm64)):
            paths.append(os.path.join(self.dir, "imports-%s.txt" % arch))
            with open(paths[-1], "w") as f:
                f.write(text)
        self.x64, self.arm64 = paths
        return check_library.check_drift(
            ("x64", self.x64, set(x64_only)),
            ("arm64", self.arm64, set(arm64_only)))

    def test_two_equal_lists_pass(self):
        text = "# header\nhelper system\nother weak\n"
        self.assertEqual([], self.lists(text, text))

    def test_a_name_in_one_list_only_fails_naming_it_and_the_other_file(
            self):
        problems = self.lists("helper system\nadded system\n",
                              "helper system\n")
        self.assertEqual(1, len(problems))
        self.assertIn("added", problems[0])
        self.assertIn(self.arm64, problems[0])
        # How to bring that list up to date: from its own library.
        self.assertIn("python3 build-client.py --arch arm64", problems[0])
        self.assertIn("--imports %s --update-imports" % self.arm64,
                      problems[0])

    def test_a_name_only_one_arch_imports_passes_when_its_set_has_it(self):
        self.assertEqual([], self.lists(
            "helper system\nfloor system\n",
            "helper system\nguard system\n",
            x64_only=["floor"], arm64_only=["guard"]))

    def test_a_name_of_a_set_that_is_in_both_lists_fails(self):
        problems = self.lists("floor system\n", "floor system\n",
                              x64_only=["floor"])
        self.assertEqual(1, len(problems))
        self.assertIn("floor", problems[0])
        self.assertIn("ARCH_ONLY_IMPORTS", problems[0])

    def test_a_name_of_a_set_that_is_in_neither_list_fails(self):
        problems = self.lists("helper system\n", "helper system\n",
                              arm64_only=["gone"])
        self.assertEqual(1, len(problems))
        self.assertIn("gone", problems[0])
        self.assertIn("ARCH_ONLY_IMPORTS", problems[0])

    def test_the_same_name_with_different_kinds_fails(self):
        problems = self.lists("helper system\n",
                              "helper chromium the shim replaces it\n")
        self.assertEqual(1, len(problems))
        for part in ("helper", "system", "chromium", self.x64, self.arm64):
            self.assertIn(part, problems[0])

    def test_the_same_kind_with_different_reasons_passes(self):
        self.assertEqual([], self.lists("helper chromium one reason\n",
                                        "helper chromium another\n"))

    def test_a_new_line_does_not_hide_a_drift(self):
        problems = self.lists("added new\n", "")
        self.assertEqual(2, len(problems))
        self.assertIn("not in %s" % self.arm64, problems[0] + problems[1])
        self.assertIn("kind 'new'", problems[0] + problems[1])

    def test_a_missing_list_fails_naming_it_not_a_traceback(self):
        missing = os.path.join(self.dir, "imports-nope.txt")
        problems = check_library.check_drift(
            ("x64", self.imports("helper system\n"), set()),
            ("arm64", missing, set()))
        self.assertEqual(1, len(problems))
        self.assertIn(missing, problems[0])


class CommandLineTest(LibraryTest):
    def run_main(self, *args):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            status = check_library.main(list(args))
        return status, out.getvalue()

    def test_a_clean_library_exits_zero_and_says_what_it_checked(self):
        library = self.build(undefined=["helper"])
        status, out = self.run_main(library, "--imports",
                                    self.imports("helper system\n"))
        self.assertEqual(0, status)
        for word in ("exports", "needed", "imports"):
            self.assertIn(word, out)

    def test_a_defect_exits_one_naming_it(self):
        library = self.build(EXPORTS + ("Leaked",))
        status, out = self.run_main(library, "--imports", self.imports(""))
        self.assertEqual(1, status)
        self.assertIn("Leaked", out)

    def test_a_missing_imports_file_fails_naming_it_not_a_traceback(self):
        library = self.build()
        missing = os.path.join(self.dir, "imports-nope.txt")
        status, out = self.run_main(library, "--imports", missing)
        self.assertEqual(1, status)
        self.assertIn(missing, out)
        self.assertIn("regenerate", out)


if __name__ == "__main__":
    unittest.main()
