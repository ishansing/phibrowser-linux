#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of check_i18n.py. Run: python3 tools/check_i18n_test.py

Each test builds a small tree shaped like this repository (i18n/en/,
i18n/notes/, ui/src/) in a temporary directory and runs the script as a
command. The rules are those of i18n/README.md.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.dirname(TOOLS_DIR)


class CheckI18nTest(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp(prefix="check_i18n_test.")
        self.addCleanup(shutil.rmtree, self.repo)
        # A tree that passes: one catalog, its notes, a page that uses it.
        self.catalog("about", {"about.title": "Version {0} ({1})",
                               "linux.about.unknown": "Unknown"})
        self.write("i18n/notes/about.json",
                   json.dumps({"about.title": "Mac AboutView.swift:177"}))
        self.write("ui/src/about/App.tsx",
                   "t('about.title', v, b); t(\"linux.about.unknown\");\n")

    def write(self, name, text):
        path = os.path.join(self.repo, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def catalog(self, area, entries):
        self.write("i18n/en/%s.json" % area, json.dumps(entries, indent=2))

    def use(self, *keys):
        self.write("ui/src/more.ts", "".join("t('%s');\n" % k for k in keys))

    def check(self, repo=None):
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "check_i18n.py"),
             "--repo", repo or self.repo], capture_output=True, text=True)

    def assert_fails(self, *lines):
        result = self.check()
        self.assertEqual(1, result.returncode, result.stdout)
        for line in lines:
            self.assertIn(line, result.stdout)
        self.assertIn("i18n/README.md", result.stderr)

    def test_a_tree_that_keeps_the_rules_passes_quietly(self):
        result = self.check()
        self.assertEqual((0, "", ""),
                         (result.returncode, result.stdout, result.stderr))

    def test_this_repository_passes(self):
        result = self.check(REPO_DIR)
        self.assertEqual((0, "", ""),
                         (result.returncode, result.stdout, result.stderr))

    def test_no_catalog_fails(self):
        # A check that ran on nothing is not a pass.
        shutil.rmtree(os.path.join(self.repo, "i18n"))
        self.assert_fails("i18n/en: no catalog")

    def test_a_catalog_that_is_not_an_object_fails(self):
        self.write("i18n/en/list.json", "[\"a\"]")
        self.assert_fails("i18n/en/list.json: not a JSON object")

    def test_a_catalog_that_is_not_json_fails(self):
        self.write("i18n/en/bad.json", "{\"a.b\": ")
        self.assert_fails("i18n/en/bad.json: not JSON")

    def test_a_nested_value_fails(self):
        self.catalog("more", {"more.a": {"b": "c"}})
        self.use("more.a")
        self.assert_fails("i18n/en/more.json: more.a: not a string")

    def test_a_key_twice_in_one_file_fails(self):
        self.write("i18n/en/more.json",
                   '{"more.a": "x", "more.a": "y"}')
        self.use("more.a")
        self.assert_fails("i18n/en/more.json: more.a: twice in the file")

    def test_non_ascii_fails(self):
        with open(os.path.join(self.repo, "i18n/en/more.json"), "w",
                  encoding="utf-8") as f:
            f.write('{"more.a": "\u00a9 Phi"}')
        self.use("more.a")
        self.assert_fails("i18n/en/more.json:1:13: non-ASCII character "
                          "U+00A9 (write it as \\u00a9)")

    def test_a_byte_that_is_not_utf8_is_named_as_a_byte(self):
        with open(os.path.join(self.repo, "i18n/en/more.json"), "wb") as f:
            f.write(b'{"more.a": "\xff"}')
        self.use("more.a")
        self.assert_fails("i18n/en/more.json:1:13: byte 0xFF (not UTF-8)")

    def test_an_escaped_character_passes(self):
        self.write("i18n/en/more.json", '{"more.a": "\\u00a9 Phi"}')
        self.use("more.a")
        self.assertEqual(0, self.check().returncode)

    def test_a_badly_formed_key_fails(self):
        for key in ("about", "about..x", "about.1x", "about.x-y", ".about.x",
                    "about.x."):
            with self.subTest(key):
                self.catalog("more", {key: "x"})
                self.use(key)
                self.assert_fails("i18n/en/more.json: %s: not a key of the "
                                  "form word.word" % key)

    def test_a_key_in_two_catalogs_fails(self):
        self.catalog("more", {"about.title": "x {0} {1}"})
        self.assert_fails("i18n/en/more.json: about.title: also in "
                          "i18n/en/about.json")

    def test_a_key_in_the_client_catalog_and_a_page_catalog_with_the_same_text_passes(self):
        # The same Mac key shown by a page and by the client's dialog.
        self.catalog("client", {"about.title": "Version {0} ({1})"})
        self.write("client/dialog.cc", 'T("about.title");\n')
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_key_in_the_client_catalog_and_a_page_catalog_with_another_text_fails(self):
        self.catalog("client", {"about.title": "Build {0} ({1})"})
        self.write("client/dialog.cc", 'T("about.title");\n')
        self.assert_fails("about.title: the client and a page show it with "
                          "different texts",
                          "i18n/en/client.json: 'Build {0} ({1})'",
                          "i18n/en/about.json: 'Version {0} ({1})'")

    def test_a_key_in_the_client_catalog_and_two_page_catalogs_fails(self):
        self.catalog("client", {"about.title": "Version {0} ({1})"})
        self.write("client/dialog.cc", 'T("about.title");\n')
        self.catalog("more", {"about.title": "Version {0} ({1})"})
        self.assert_fails("about.title: also in")

    def test_a_placeholder_gap_fails(self):
        self.catalog("more", {"more.a": "{0} and {2}"})
        self.use("more.a")
        self.assert_fails("i18n/en/more.json: more.a: placeholders {0}, {2} "
                          "are not {0}, {1}, ... without a gap")

    def test_a_placeholder_not_from_zero_fails(self):
        self.catalog("more", {"more.a": "only {1}"})
        self.use("more.a")
        self.assert_fails("i18n/en/more.json: more.a: placeholders {1}")

    def test_a_repeated_placeholder_passes(self):
        self.catalog("more", {"more.a": "{0} and {0} and {1}"})
        self.use("more.a")
        self.assertEqual(0, self.check().returncode)

    def test_a_named_placeholder_fails(self):
        self.catalog("more", {"more.a": "Version {version}"})
        self.use("more.a")
        self.assert_fails("i18n/en/more.json: more.a: placeholder {version} "
                          "is not positional")

    def test_a_brace_that_is_not_a_position_fails(self):
        # The page shows these as they are: only {0}, {1}, ... are filled.
        for text in ("a {} b", "a { 0 } b", "a {-1} b", "a {\\u0663} b"):
            with self.subTest(text):
                self.write("i18n/en/more.json",
                           '{"more.a": "%s"}' % text)
                self.use("more.a")
                self.assert_fails("i18n/en/more.json: more.a: placeholder")

    def test_a_mac_format_fails(self):
        for text in ("Version %@", "%d tabs", "%lld tabs", "By %1$@"):
            with self.subTest(text):
                self.catalog("more", {"more.a": text})
                self.use("more.a")
                self.assert_fails("i18n/en/more.json: more.a: Mac format",
                                  "write {0}, {1}, ...")

    def test_one_without_other_fails(self):
        self.catalog("more", {"more.tabs.one": "{0} tab"})
        self.use("more.tabs")
        self.assert_fails("i18n/en/more.json: more.tabs.one: no "
                          "more.tabs.other")

    def test_other_without_one_fails(self):
        self.catalog("more", {"more.tabs.other": "{0} tabs"})
        self.use("more.tabs")
        self.assert_fails("i18n/en/more.json: more.tabs.other: no "
                          "more.tabs.one")

    def test_a_plural_pair_used_by_its_base_passes(self):
        self.catalog("more", {"more.tabs.one": "{0} tab",
                              "more.tabs.other": "{0} tabs"})
        self.write("ui/src/more.tsx", "tn('more.tabs', n, n);\n")
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_key_used_nowhere_fails(self):
        self.catalog("more", {"more.a": "x"})
        self.assert_fails("i18n/en/more.json: more.a: used nowhere")

    def test_a_key_used_only_in_a_test_fails(self):
        self.catalog("more", {"more.a": "x"})
        self.write("ui/src/more.test.ts", "t('more.a');\n")
        self.assert_fails("i18n/en/more.json: more.a: used nowhere")

    def test_a_key_only_in_a_longer_string_is_not_used(self):
        self.catalog("more", {"more.a": "x"})
        self.write("ui/src/more.ts", "t('more.a.b'); // more.a\n")
        self.assert_fails("i18n/en/more.json: more.a: used nowhere")

    def test_a_key_in_a_template_literal_is_used(self):
        self.catalog("more", {"more.a": "x"})
        self.write("ui/src/more.ts", "t(`more.a`);\n")
        self.assertEqual(0, self.check().returncode)

    # The client's catalog (i18n/en/client.json): its keys are used by the
    # C++ under client/, through i18n::T, i18n::Tf and i18n::Tn.

    def client(self, entries, code="", name="client/dialog.cc"):
        self.catalog("client", entries)
        if code:
            self.write(name, code)

    def test_a_client_key_used_in_the_clients_code_passes(self):
        self.client({"client.a": "x", "client.b": "y"},
                    'T("client.a");\n')
        self.write("client/strings.h", 'constexpr char k[] = "client.b";\n')
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_client_key_used_only_by_a_page_fails(self):
        self.client({"client.a": "x"})
        self.use("client.a")
        self.assert_fails("i18n/en/client.json: client.a: used nowhere (no "
                          "non-test file under client holds it")

    def test_a_client_key_used_only_in_a_client_test_fails(self):
        self.client({"client.a": "x"}, 'T("client.a");\n',
                    name="client/test/dialog_unittest.cc")
        self.assert_fails("i18n/en/client.json: client.a: used nowhere")

    def test_the_old_text_header_returning_fails(self):
        self.write("client/ui_strings.h", "// the words\n")
        self.assert_fails("client/ui_strings.h: the client's texts are keys of "
                          "i18n/en/client.json now; remove this header")

    def test_an_include_of_the_old_text_header_fails(self):
        self.write("client/dialog.cc",
                   '#include "client/a.h"\n#include "client/ui_strings.h"\n')
        self.assert_fails("client/dialog.cc:2: includes ui_strings.h")

    def test_a_use_of_the_old_text_constants_fails(self):
        self.write("client/test/dialog_unittest.cc",
                   "EXPECT_EQ(x, ui_strings::kCancel);\n")
        self.assert_fails("client/test/dialog_unittest.cc:1: uses ui_strings::")

    def test_code_that_names_no_old_header_passes(self):
        self.write("client/dialog.cc",
                   '#include "client/i18n.h"\n// ui_strings.h is gone\n')
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_page_key_used_only_by_the_client_fails(self):
        self.write("ui/src/about/App.tsx", "t('about.title', v, b);\n")
        self.client({"client.a": "x"},
                    'T("client.a"); T("linux.about.unknown");\n')
        self.assert_fails("i18n/en/about.json: linux.about.unknown: used "
                          "nowhere (no non-test file under ui/src")

    def test_a_client_plural_pair_used_by_its_base_passes(self):
        self.client({"client.tabs.one": "{0} tab",
                     "client.tabs.other": "{0} tabs"},
                    'i18n::Tn("client.tabs", n, {count});\n')
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_call_with_a_key_the_client_catalog_lacks_fails(self):
        self.client({"client.a": "x {0}"},
                    'i18n::T("client.a");\n'
                    'x = i18n::Tf(\n    "client.typo", {name});\n')
        self.assert_fails('client/dialog.cc:2: i18n::Tf("client.typo"): no '
                          "such key in i18n/en/client.json")

    def test_every_call_form_with_a_known_key_passes(self):
        self.client({"client.a": "x {0}", "client.n.one": "one",
                     "client.n.other": "other"},
                    'i18n::T("client.a"); i18n::Tf("client.a", {x});\n'
                    'i18n::Tn("client.n", 2, {});\n')
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_call_with_an_unknown_key_in_a_client_test_fails(self):
        self.client({"client.a": "x"}, 'i18n::T("client.a");\n')
        self.write("client/test/dialog_unittest.cc",
                   'EXPECT_EQ("x", i18n::T("client.gone"));\n')
        self.assert_fails('client/test/dialog_unittest.cc:1: '
                          'i18n::T("client.gone"): no such key')

    def test_a_tn_call_needs_both_plural_forms(self):
        self.client({"client.n.one": "one", "client.n.other": "other",
                     "client.m.one": "one"},
                    'i18n::Tn("client.n", 1, {}); i18n::Tn("client.m", 1, '
                    '{});\n')
        self.assert_fails('client/dialog.cc:1: i18n::Tn("client.m"): no such '
                          "key in i18n/en/client.json: client.m.other",
                          "i18n/en/client.json: client.m.one: no "
                          "client.m.other")

    def test_a_tn_call_with_a_full_key_fails(self):
        # Tn takes the base; "client.n.one" would look up client.n.one.one.
        self.client({"client.n.one": "one", "client.n.other": "other"},
                    'i18n::Tn("client.n", 1, {}); i18n::Tn("client.n.one", 1, '
                    '{});\n')
        self.assert_fails('i18n::Tn("client.n.one"): no such key')

    def test_a_page_importing_the_client_catalog_fails(self):
        self.client({"client.a": "x"}, 'i18n::T("client.a");\n')
        self.write("ui/src/about/i18n.ts",
                   "import about from '../../../i18n/en/about.json';\n"
                   "import client from '../../../i18n/en/client.json';\n")
        self.assert_fails("ui/src/about/i18n.ts:2: imports "
                          "i18n/en/client.json, the client's texts")

    def test_a_page_importing_any_languages_client_catalog_fails(self):
        self.client({"client.a": "x"}, 'i18n::T("client.a");\n')
        self.write("ui/src/about/i18n.ts",
                   "import de from '../../../i18n/de/client.json';\n")
        self.assert_fails("ui/src/about/i18n.ts:1: imports "
                          "i18n/de/client.json, the client's texts")

    def test_a_page_importing_its_own_catalog_passes(self):
        self.client({"client.a": "x"}, 'i18n::T("client.a");\n')
        self.write("ui/src/about/i18n.ts",
                   "import about from '../../../i18n/en/about.json';\n")
        result = self.check()
        self.assertEqual((0, ""), (result.returncode, result.stdout))

    def test_a_note_for_a_key_the_catalog_lacks_fails(self):
        self.write("i18n/notes/about.json",
                   json.dumps({"about.gone": "was here"}))
        self.assert_fails("i18n/notes/about.json: about.gone: not in "
                          "i18n/en/about.json")

    def test_notes_without_their_catalog_fail(self):
        self.write("i18n/notes/other.json", json.dumps({"other.a": "x"}))
        self.assert_fails("i18n/notes/other.json: other.a: not in "
                          "i18n/en/other.json")

    def test_notes_of_a_broken_catalog_are_not_reported_again(self):
        self.write("i18n/en/about.json", "{")
        result = self.check()
        self.assertIn("i18n/en/about.json: not JSON", result.stdout)
        self.assertNotIn("i18n/notes/about.json", result.stdout)

    def test_notes_are_checked_for_shape_too(self):
        self.write("i18n/notes/about.json", json.dumps({"about.title": 3}))
        self.assert_fails("i18n/notes/about.json: about.title: not a string")


if __name__ == "__main__":
    unittest.main()
