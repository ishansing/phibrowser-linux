#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of check_datacore_includes.py. Run:
python3 tools/check_datacore_includes_test.py

Each test builds a small datacore/ tree in a temporary directory and runs the
script as a command. The rule is datacore/README.md's.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(TOOLS_DIR, "check_datacore_includes.py")
OS_WORD = "linux"


class CheckDatacoreIncludesTest(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp(prefix="check_datacore_includes_test.")
        self.addCleanup(shutil.rmtree, self.repo)
        # A tree that passes: standard headers, its own files, phi_core.h.
        self.write("datacore/codec/wire.h",
                   "#include <cstdint>\n#include <vector>\n")
        self.write("datacore/codec/wire.cc",
                   '#include "datacore/codec/wire.h"\n'
                   "#include <phi_core.h>\n#include <string_view>\n")
        self.write("datacore/README.md", "# Data core kernel\n")

    def write(self, name, text):
        path = os.path.join(self.repo, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def check(self):
        return subprocess.run([sys.executable, SCRIPT, "--repo", self.repo],
                              capture_output=True, text=True)

    def assert_fails(self, *lines):
        result = self.check()
        self.assertEqual(1, result.returncode, result.stdout)
        for line in lines:
            self.assertIn(line, result.stdout)
        self.assertEqual(len(lines), len(result.stdout.splitlines()),
                         result.stdout)

    def test_a_tree_that_keeps_the_rule_passes_quietly(self):
        self.assertEqual((0, "", ""), (lambda r: (r.returncode, r.stdout,
                                                  r.stderr))(self.check()))

    def test_the_runtime_may_use_atomics_and_containers(self):
        self.write("datacore/runtime/mount.cc",
                   "#include <atomic>\n#include <functional>\n")
        self.assertEqual(0, self.check().returncode)

    def test_a_thread_or_clock_header_in_the_runtime_is_reported(self):
        self.write("datacore/runtime/mount.cc",
                   "#include <atomic>\n#include <thread>\n"
                   "#include <chrono>\n")
        self.assert_fails("datacore/runtime/mount.cc:2: #include <thread> "
                          "in the runtime",
                          "datacore/runtime/mount.cc:3: #include <chrono> "
                          "in the runtime")

    def test_a_lock_named_in_the_runtime_is_reported(self):
        self.write("datacore/runtime/mount.h",
                   "#include <vector>\nstd::mutex lock_;\n")
        self.assert_fails("datacore/runtime/mount.h:2: std::mutex in the "
                          "runtime")

    def test_other_waits_clocks_and_files_in_the_runtime_are_reported(self):
        self.write("datacore/runtime/a.cc",
                   "#include <future>\n#include <ctime>\n#include <cstdio>\n"
                   "std::condition_variable c;\nstd::ifstream f;\n")
        self.assert_fails(
            "datacore/runtime/a.cc:1: #include <future> in the runtime",
            "datacore/runtime/a.cc:2: #include <ctime> in the runtime",
            "datacore/runtime/a.cc:3: #include <cstdio> in the runtime",
            "datacore/runtime/a.cc:4: std::condition_variable in the runtime",
            "datacore/runtime/a.cc:5: std::ifstream in the runtime")

    def test_the_read_model_is_held_to_the_same_rule(self):
        # datacore/model: no thread, lock, clock or file either.
        self.write("datacore/model/read_model.cc",
                   "#include <memory>\n#include <mutex>\n"
                   "std::thread t;\n")
        self.assert_fails(
            "datacore/model/read_model.cc:2: #include <mutex> in the model",
            "datacore/model/read_model.cc:3: std::thread in the model")

    def test_the_sync_layer_is_held_to_the_same_rule(self):
        # datacore/sync: its state hops through the platform's
        # sequence; no thread, lock, clock or file of its own.
        self.write("datacore/sync/sync_router.cc",
                   "#include <memory>\n#include <mutex>\n"
                   "std::thread t;\n")
        self.assert_fails(
            "datacore/sync/sync_router.cc:2: #include <mutex> in the sync",
            "datacore/sync/sync_router.cc:3: std::thread in the sync")

    def test_the_codec_is_not_held_to_the_runtime_rule(self):
        self.write("datacore/codec/a.cc", "#include <chrono>\n")
        self.assertEqual(0, self.check().returncode)

    def test_a_client_header_is_reported_with_file_and_line(self):
        self.write("datacore/codec/a.cc",
                   '#include <string>\n#include "client/x.h"\n')
        self.assert_fails('datacore/codec/a.cc:2: #include "client/x.h"')

    def test_a_library_header_is_reported(self):
        self.write("datacore/codec/a.h", "#include <sqlite3.h>\n")
        self.assert_fails("datacore/codec/a.h:1: #include <sqlite3.h>")

    def test_a_header_without_extension_outside_the_standard_is_reported(
            self):
        self.write("datacore/codec/a.h", "#include <gtest>\n")
        self.assert_fails("datacore/codec/a.h:1: #include <gtest>")

    def test_a_system_header_with_a_directory_is_reported(self):
        self.write("datacore/codec/a.h", "  #  include <sys/types.h>\n")
        self.assert_fails("datacore/codec/a.h:1: #include <sys/types.h>")

    def test_includes_in_other_source_files_are_checked(self):
        self.write("datacore/codec/a.inc", "#include <sqlite3.h>\n")
        self.assert_fails("datacore/codec/a.inc:1: #include <sqlite3.h>")

    def test_phi_core_h_passes_in_either_spelling(self):
        self.write("datacore/codec/a.h",
                   '#include <phi_core.h>\n#include "phi_core.h"\n')
        self.assertEqual(0, self.check().returncode)

    def test_an_include_by_macro_is_reported(self):
        self.write("datacore/codec/a.h", "#include HEADER\n")
        self.assert_fails("datacore/codec/a.h:1: #include HEADER")

    def test_the_os_word_in_a_source_line_is_reported(self):
        self.write("datacore/codec/a.cc",
                   "int x;\n// Only on %s.\n" % OS_WORD.capitalize())
        self.assert_fails("datacore/codec/a.cc:2: names the platform")

    def test_the_os_word_in_a_path_is_reported(self):
        self.write("datacore/%s/a.h" % OS_WORD, "int x;\n")
        self.assert_fails("datacore/%s/a.h: names the platform" % OS_WORD)

    def test_the_os_word_in_a_script_is_reported(self):
        self.write("datacore/tools/gen.py", "PLATFORM = '%s'\n" % OS_WORD)
        self.assert_fails("datacore/tools/gen.py:1: names the platform")

    def test_the_readme_rule_sentence_is_excepted(self):
        self.write("datacore/README.md",
                   "# Data core kernel\n\nNothing here names %s. "
                   "<!-- the include rule -->\n" % OS_WORD)
        self.assertEqual(0, self.check().returncode)

    def test_the_exception_holds_only_in_the_readme(self):
        self.write("datacore/codec/a.h",
                   "// %s <!-- the include rule -->\n" % OS_WORD)
        self.assert_fails("datacore/codec/a.h:1: names the platform")

    def test_a_missing_directory_fails(self):
        shutil.rmtree(os.path.join(self.repo, "datacore"))
        result = self.check()
        self.assertEqual(1, result.returncode)
        self.assertIn("no datacore/", result.stdout)

    def test_the_real_tree_passes(self):
        repo = os.path.dirname(TOOLS_DIR)
        result = subprocess.run([sys.executable, SCRIPT, "--repo", repo],
                                capture_output=True, text=True)
        self.assertEqual((0, ""), (result.returncode, result.stdout))


if __name__ == "__main__":
    unittest.main()
