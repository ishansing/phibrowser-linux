#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of gen-emoji-catalog.py. Run: python3 tools/gen_emoji_catalog_test.py"""

import importlib.util
import os
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "gen_emoji_catalog", os.path.join(HERE, "gen-emoji-catalog.py"))
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)


def item(text, variants=()):
    return {"id": "-".join("%04X" % ord(c) for c in text), "text": text,
            "name": "n", "subgroup": "s",
            "skinVariants": [{"id": "-".join("%04X" % ord(c) for c in v),
                              "text": v, "name": "v"} for v in variants]}


ROCKET = "\U0001F680"
WAVE = "\U0001F44B"
LIGHT = "\U0001F3FB"


class IdsTest(unittest.TestCase):
    def test_base_emoji_and_their_skin_variants_in_order(self):
        catalog = {"groups": [
            {"name": "A", "items": [item(ROCKET), item(WAVE, [WAVE + LIGHT])]},
            {"name": "B", "items": [item("\u00a9\ufe0f")]}]}
        self.assertEqual(gen.ids_of(catalog),
                         (["1F680", "1F44B", "1F44B-1F3FB", "00A9-FE0F"], 3, 1))

    def test_an_id_that_is_not_the_code_points_of_its_text_is_refused(self):
        wrong = item(ROCKET)
        wrong["id"] = "1F681"
        with self.assertRaises(SystemExit):
            gen.ids_of({"groups": [{"name": "A", "items": [wrong]}]})

    def test_an_id_without_the_zero_padding_is_refused(self):
        short = item("\u00a9\ufe0f")
        short["id"] = "A9-FE0F"
        with self.assertRaises(SystemExit):
            gen.ids_of({"groups": [{"name": "A", "items": [short]}]})

    def test_a_repeated_id_is_refused(self):
        with self.assertRaises(SystemExit):
            gen.ids_of({"groups": [{"name": "A",
                                    "items": [item(ROCKET), item(ROCKET)]}]})

    def test_two_texts_equal_without_variation_selectors_are_refused(self):
        # The client finds an emoji by its text with U+FE0E / U+FE0F
        # dropped (Mac EmojiCatalog.id(forText:)); two such would be one.
        with self.assertRaises(SystemExit):
            gen.ids_of({"groups": [{"name": "A", "items": [
                item("\u2764\ufe0f"), item("\u2764")]}]})


class CppTableTest(unittest.TestCase):
    def test_the_table_lists_each_id_and_reads_back(self):
        ids = ["1F680", "1F44B-1F3FB", "00A9-FE0F"]
        text = gen.cpp_table(ids)
        self.assertIn("std::array<const char*, 3> kEmojiIds", text)
        self.assertIn('    "1F44B-1F3FB",\n', text)
        self.assertIn(gen.MAC_COMMIT, text)
        self.assertTrue(all(ord(c) < 128 for c in text))
        with tempfile.NamedTemporaryFile("w", suffix=".h", delete=False) as f:
            f.write(text)
        self.addCleanup(os.unlink, f.name)
        self.assertEqual(gen.read_cpp_table(f.name), ids)


class TsCatalogTest(unittest.TestCase):
    def test_groups_items_names_subgroups_and_variants_in_order(self):
        catalog = {"groups": [
            {"name": "A & B", "items": [item(ROCKET), item(WAVE, [WAVE + LIGHT])]},
            {"name": "C", "items": [dict(item("\u00a9\ufe0f"), name="pi\u00f1ata")]}]}
        text = gen.ts_catalog(catalog)
        self.assertTrue(all(ord(c) < 128 for c in text))
        self.assertIn(gen.MAC_COMMIT, text)
        self.assertIn("export const EMOJI_GROUPS: readonly EmojiGroup[] = [", text)
        self.assertIn('  {\n    name: "A & B",\n    items: [\n', text)
        self.assertIn('      { id: "1F680", name: "n", subgroup: "s", variants: [] },\n', text)
        self.assertIn('      { id: "1F44B", name: "n", subgroup: "s", '
                      'variants: [{ id: "1F44B-1F3FB", name: "v" }] },\n', text)
        self.assertIn('name: "pi\\u00f1ata"', text)
        with tempfile.NamedTemporaryFile("w", suffix=".ts", delete=False) as f:
            f.write(text)
        self.addCleanup(os.unlink, f.name)
        self.assertEqual(gen.read_ts_catalog(f.name),
                         (["A & B", "C"], ["1F680", "1F44B", "1F44B-1F3FB", "00A9-FE0F"]))


class CommittedTableTest(unittest.TestCase):
    """Runs in every --check (tools/*_test.py) without the Mac repository."""

    def setUp(self):
        self.ids = gen.read_cpp_table(gen.CPP_OUT)

    def test_it_holds_mac_catalog_numbers(self):
        # Mac f616b194 Resources/Emoji/emoji-catalog.json: Unicode 17.0,
        # 1914 base emoji and 1705 skin variants.
        self.assertEqual(gen.MAC_COMMIT, "f616b194ceb33a8b40977ad2916d357b66142697")
        self.assertEqual((gen.EXPECTED_BASE, gen.EXPECTED_VARIANTS), (1914, 1705))
        self.assertEqual(len(self.ids), 1914 + 1705)
        self.assertEqual(len(set(self.ids)), len(self.ids))

    def test_it_is_what_the_generator_writes(self):
        with open(gen.CPP_OUT, encoding="utf-8") as f:
            self.assertEqual(f.read(), gen.cpp_table(self.ids))

    def test_every_id_is_upper_case_code_points(self):
        for emoji_id in self.ids:
            self.assertRegex(emoji_id, r"^[0-9A-F]{4,6}(-[0-9A-F]{4,6})*$")

    def test_the_page_catalog_has_the_same_ids_in_the_same_order(self):
        groups, ids = gen.read_ts_catalog(gen.TS_OUT)
        self.assertEqual(ids, self.ids)
        # Mac's nine groups in Unicode's order.
        self.assertEqual(groups, [
            "Smileys & Emotion", "People & Body", "Animals & Nature",
            "Food & Drink", "Travel & Places", "Activities", "Objects",
            "Symbols", "Flags"])

    def test_the_built_in_space_icons_are_in_it(self):
        # The Incognito Space's ninja and the agent Space's robot.
        self.assertIn("1F977", self.ids)
        self.assertIn("1F916", self.ids)
        for sample in ("1F680", "1F44D-1F3FB", "1F469-200D-1F4BB",
                       "1F1EF-1F1F5", "2764-FE0F", "0023-FE0F-20E3"):
            self.assertIn(sample, self.ids)


class HeaderTest(unittest.TestCase):
    def test_generated_files_carry_the_license_header(self):
        texts = [gen.cpp_table([]), gen.ts_catalog({})]
        for path in (gen.CPP_OUT, gen.TS_OUT):
            with open(path, encoding="utf-8") as f:
                texts.append(f.read())
        for text in texts:
            self.assertTrue(text.startswith(
                "// Copyright 2026 Phinomenon Inc.\n"
                "// Licensed under the Apache License, Version 2.0; see the"
                " LICENSE file.\n"), text[:120])


if __name__ == "__main__":
    unittest.main()
