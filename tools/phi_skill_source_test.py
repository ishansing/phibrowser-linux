#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of phi_skill_source.py. Run: python3 tools/phi_skill_source_test.py"""

import hashlib
import json
import os
import shutil
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import phi_skill_source  # noqa: E402


def sha(text):
    return hashlib.sha256(text.encode()).hexdigest()


class SourceRecordTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="phi_skill_source_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.files = {"SKILL.md": "skill\n", "scripts/lib/cdp.mjs": "cdp\n"}
        for name, text in self.files.items():
            self.write(name, text)
        self.record = {"repository": "r", "commit": "c", "path": "p",
                       "files": {n: {"source": sha(t)}
                                 for n, t in self.files.items()}}
        self.changes = "# Linux changes\n"
        self.save()

    def write(self, name, text):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)

    def save(self):
        self.write("SOURCE.json", json.dumps(self.record))
        self.write("LINUX-CHANGES.md", self.changes)

    def test_a_copy_equal_to_its_source_has_no_problem(self):
        self.assertEqual([], phi_skill_source.problems(self.dir))

    def test_an_edit_the_record_does_not_know_is_a_problem(self):
        self.write("SKILL.md", "edited\n")
        found = phi_skill_source.problems(self.dir)
        self.assertEqual(1, len(found))
        self.assertIn("SKILL.md", found[0])

    def test_a_recorded_edit_the_list_does_not_name_is_a_problem(self):
        self.write("SKILL.md", "edited\n")
        self.record["files"]["SKILL.md"]["linux"] = sha("edited\n")
        self.save()
        found = phi_skill_source.problems(self.dir)
        self.assertEqual(1, len(found))
        self.assertIn("LINUX-CHANGES.md", found[0])

    def test_a_recorded_edit_the_list_names_is_accepted(self):
        self.write("SKILL.md", "edited\n")
        self.record["files"]["SKILL.md"]["linux"] = sha("edited\n")
        self.changes += "## `SKILL.md`\n\nwhy\n"
        self.save()
        self.assertEqual([], phi_skill_source.problems(self.dir))

    def test_an_edit_after_the_record_is_a_problem_again(self):
        self.record["files"]["SKILL.md"]["linux"] = sha("edited\n")
        self.changes += "## `SKILL.md`\n"
        self.save()
        self.write("SKILL.md", "edited twice\n")
        found = phi_skill_source.problems(self.dir)
        self.assertEqual(1, len(found))
        self.assertIn("SKILL.md", found[0])

    def test_a_file_the_record_does_not_list_is_a_problem(self):
        self.write("scripts/new.mjs", "new\n")
        found = phi_skill_source.problems(self.dir)
        self.assertEqual(1, len(found))
        self.assertIn("scripts/new.mjs", found[0])

    def test_a_listed_file_that_is_gone_is_a_problem(self):
        os.remove(os.path.join(self.dir, "SKILL.md"))
        found = phi_skill_source.problems(self.dir)
        self.assertEqual(1, len(found))
        self.assertIn("SKILL.md", found[0])

    def test_record_keeps_the_hash_of_an_edited_file_only(self):
        self.write("SKILL.md", "edited\n")
        phi_skill_source.record_linux_hashes(self.dir)
        with open(os.path.join(self.dir, "SOURCE.json")) as f:
            files = json.load(f)["files"]
        self.assertEqual(sha("edited\n"), files["SKILL.md"]["linux"])
        self.assertNotIn("linux", files["scripts/lib/cdp.mjs"])
        self.assertEqual(sha("skill\n"), files["SKILL.md"]["source"])


class RealDirectoryTest(unittest.TestCase):
    def test_the_skill_directory_matches_its_record_and_list(self):
        self.assertEqual([], phi_skill_source.problems(
            phi_skill_source.SKILL_DIR))

    def read(self, name):
        with open(os.path.join(phi_skill_source.SKILL_DIR, name)) as f:
            return " ".join(f.read().split())

    def test_the_notes_say_a_handoff_shows_the_card(self):
        # The card is served, so neither note may list the prompt as not
        # served.
        for name in ("SKILL.md", "LINUX-CHANGES.md"):
            text = self.read(name)
            self.assertNotIn("prompt that shows a handoff", text, name)
            self.assertIn('the card "The agent needs you" in the host Phi '
                          'window', text, name)
            # The card is skipped for the Space the window shows
            # (client/agent_handoff.h); the pill speaks there.
            self.assertIn('already shows your Space has no card', text, name)

    def test_the_notes_serve_the_user_context(self):
        # The user context is served since the target verbs see the named
        # Spaces; the text says what differs on Linux.
        for name in ("SKILL.md", "LINUX-CHANGES.md"):
            text = self.read(name)
            self.assertIn("shadow windows; deleting", text, name)
            self.assertNotIn("the user context of", text, name)
            self.assertIn("The user context, `enterContext({kind:'user'})`",
                          text, name)
        text = self.read("SKILL.md")
        for phrase in ("binds to the tab the user has selected",
                       "the Phi window keeps showing the Space it showed",
                       "verb that carries one of the user's Spaces "
                       "names it, reads included, when the Space has an "
                       "open window",
                       "an `openSpaceTab` that has to open the Space's "
                       "window does not name it",
                       "lasts until Phi exits",
                       "counts only while the switch is on",
                       "`resolveTabIds` answers `-1`",
                       "answer `unknown_target`"):
            self.assertIn(phrase, text)
        self.assertIn("LINUX: the user context is served",
                      self.read("references/management.md"))

    def test_the_record_names_the_windows_commit(self):
        with open(os.path.join(phi_skill_source.SKILL_DIR,
                               "SOURCE.json")) as f:
            record = json.load(f)
        self.assertEqual("phibrowser-win", record["repository"])
        self.assertTrue(record["commit"].startswith("84bf7da"))
        self.assertEqual(16, len(record["files"]))


if __name__ == "__main__":
    unittest.main()
