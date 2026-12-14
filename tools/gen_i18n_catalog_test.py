#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of gen-i18n-catalog.py. Run: python3 tools/gen_i18n_catalog_test.py

Each test writes a small i18n/ tree (i18n/<language>/client.json, and
i18n/notes/) in a temporary directory, runs the script as a command and
reads the C++ file it wrote. Whether that file compiles and finds the texts
is client/test/i18n_unittest.cc's part (built from the real i18n/).
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))


class GenI18nCatalogTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="gen_i18n_catalog_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.i18n = os.path.join(self.dir, "i18n")
        self.output = os.path.join(self.dir, "out", "gen", "i18n_catalog.cc")

    def catalog(self, language, entries, area="client"):
        path = os.path.join(self.i18n, language, area + ".json")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="ascii") as f:
            json.dump(entries, f, indent=2)  # ensure_ascii: \uXXXX

    def generate(self):
        result = subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "gen-i18n-catalog.py"),
             self.i18n, self.output], capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr)
        with open(self.output, encoding="ascii") as f:
            return f.read()

    def test_entries_are_written_sorted_by_key(self):
        self.catalog("en", {"b.key": "B", "a.key": "A", "a.b": "AB"})
        text = self.generate()
        self.assertIn('    {"a.b", "AB"},\n'
                      '    {"a.key", "A"},\n'
                      '    {"b.key", "B"},\n', text)

    def test_a_character_outside_ascii_is_written_as_its_utf8_bytes(self):
        self.catalog("en", {"a.key": "Can\u2019t"})
        self.assertIn('{"a.key", "Can\\xE2\\x80\\x99t"}', self.generate())

    def test_a_byte_escape_never_runs_into_a_following_hex_digit(self):
        # "\xE2\x80\x99d" would read as the escape \x99d: one wrong byte.
        self.catalog("en", {"a.key": "\u2019d", "b.key": "\u2019G"})
        text = self.generate()
        self.assertIn('{"a.key", "\\xE2\\x80\\x99" "d"}', text)
        # G is no hex digit: no break needed.
        self.assertIn('{"b.key", "\\xE2\\x80\\x99G"}', text)

    def test_quotes_backslashes_and_control_characters_are_escaped(self):
        self.catalog("en", {"a.key": 'say "hi" \\ there\nnext'})
        self.assertIn('{"a.key", "say \\"hi\\" \\\\ there\\x0Anext"}',
                      self.generate())

    def test_every_language_with_a_client_catalog_gets_a_table(self):
        self.catalog("en", {"a.key": "English"})
        self.catalog("de", {"a.key": "Deutsch"})
        self.catalog("fr", {"a.key": "x"}, area="about")  # Not the client's.
        text = self.generate()
        self.assertIn('{"a.key", "English"}', text)
        self.assertIn('{"a.key", "Deutsch"}', text)
        # English first (the language at start), then the others by tag.
        self.assertIn('{"en", kCatalog0},\n    {"de", kCatalog1},', text)
        self.assertNotIn('"fr"', text)

    def test_the_notes_directory_is_not_a_language(self):
        self.catalog("en", {"a.key": "English"})
        self.catalog("notes", {"a.key": "Mac File.swift:1"})
        text = self.generate()
        self.assertNotIn('"notes"', text)
        self.assertNotIn("Mac File.swift", text)

    def test_no_english_catalog_is_refused(self):
        self.catalog("de", {"a.key": "Deutsch"})
        result = subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "gen-i18n-catalog.py"),
             self.i18n, self.output], capture_output=True, text=True)
        self.assertEqual(1, result.returncode)
        self.assertIn("en/client.json", result.stderr)
        self.assertFalse(os.path.exists(self.output))

    def test_an_empty_catalog_is_refused(self):
        # A C++ array of no element is ill-formed.
        self.catalog("en", {"a.key": "A"})
        self.catalog("de", {})
        result = subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "gen-i18n-catalog.py"),
             self.i18n, self.output], capture_output=True, text=True)
        self.assertEqual(1, result.returncode)
        self.assertIn("de/client.json", result.stderr)
        self.assertFalse(os.path.exists(self.output))

    def test_an_unchanged_catalog_does_not_rewrite_the_file(self):
        self.catalog("en", {"a.key": "A"})
        self.generate()
        os.utime(self.output, (1, 1))
        self.generate()
        self.assertEqual(1, os.path.getmtime(self.output))
        self.catalog("en", {"a.key": "B"})
        self.assertIn('{"a.key", "B"}', self.generate())
        self.assertNotEqual(1, os.path.getmtime(self.output))


if __name__ == "__main__":
    unittest.main()
