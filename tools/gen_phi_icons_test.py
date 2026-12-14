#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of gen-phi-icons.py. Run: python3 tools/gen_phi_icons_test.py"""

import contextlib
import importlib.util
import io
import json
import os
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("gen_phi_icons", os.path.join(HERE, "gen-phi-icons.py"))
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)

SVG = ('<svg width="20" height="20" viewBox="0 0 20 20" fill="none" '
       'xmlns="http://www.w3.org/2000/svg">\n<g transform="translate(2 2) scale(0.8)">\n'
       '<path d="M1 1H2Z" fill="black"/>\n'
       '<path fill-rule="evenodd" clip-rule="evenodd" d="M3 3H4Z" fill="black"/>\n'
       '</g>\n</svg>\n')


class ShapeTest(unittest.TestCase):
    def shape(self, text):
        with tempfile.NamedTemporaryFile("w", suffix=".svg", delete=False) as f:
            f.write(text)
        self.addCleanup(os.unlink, f.name)
        return gen.shape_of(f.name)

    def test_paths_and_the_group_are_read(self):
        shape, digest = self.shape(SVG)
        self.assertEqual(shape, {"scaled": True, "paths": [
            {"d": "M1 1H2Z", "evenodd": False}, {"d": "M3 3H4Z", "evenodd": True}]})
        self.assertEqual(len(digest), 64)

    def test_paths_without_a_group_are_not_scaled(self):
        shape, _ = self.shape(SVG.replace('<g transform="translate(2 2) scale(0.8)">', "")
                              .replace("</g>", ""))
        self.assertFalse(shape["scaled"])

    def test_the_dark_variant_is_refused(self):
        with self.assertRaises(SystemExit):
            self.shape(SVG.replace("black", "white"))

    def test_an_element_it_does_not_carry_is_refused(self):
        with self.assertRaises(SystemExit):
            self.shape(SVG.replace("</g>", '<circle r="1" fill="black"/></g>'))

    def test_another_group_transform_is_refused(self):
        with self.assertRaises(SystemExit):
            self.shape(SVG.replace("scale(0.8)", "scale(0.5)"))

    def test_a_refusal_names_the_file(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), self.assertRaises(SystemExit):
            self.shape(SVG.replace("black", "white"))
        self.assertIn(".svg", err.getvalue())

    def test_another_size_is_refused(self):
        with self.assertRaises(SystemExit):
            self.shape(SVG.replace('width="20"', 'width="24"'))


class CatalogTest(unittest.TestCase):
    def catalog(self, body):
        root = tempfile.mkdtemp()
        path = os.path.join(root, gen.CATALOG)
        os.makedirs(os.path.dirname(path))
        with open(path, "w") as f:
            f.write("static let all: [Icon] = [\n%s\n]\nstatic let allIds" % body)
        self.addCleanup(__import__("shutil").rmtree, root)
        return root

    def test_the_set_is_the_158_of_the_mac_catalog(self):
        self.assertEqual(gen.EXPECTED_COUNT, 158)
        self.assertEqual(gen.MAC_COMMIT, "adb9b2090c28f107d4a44985dc91b8d2d2b5b722")

    def test_a_catalog_of_the_wrong_size_is_refused(self):
        root = self.catalog('Icon("mail", legacyNumber: 47),\nIcon("1", assetSlug: "number-1")')
        with self.assertRaises(SystemExit):
            gen.read_catalog(root)

    def test_names_slugs_and_legacy_numbers_are_read(self):
        lines = ['// General', 'Icon("mail", legacyNumber: 47)']
        lines += ['Icon("i%d")' % n for n in range(155)]
        lines += ['Icon("1", assetSlug: "number-1")', 'Icon("?", assetSlug: "question-mark")']
        icons = gen.read_catalog(self.catalog(",\n".join(lines)))
        self.assertEqual(icons[0], ("mail", "mail", 47))
        self.assertEqual(icons[1], ("i0", "i0", None))
        self.assertEqual(icons[-2:], [("1", "number-1", None), ("?", "question-mark", None)])

    def test_a_repeated_legacy_number_is_refused(self):
        lines = ['Icon("a", legacyNumber: 5)', 'Icon("b", legacyNumber: 5)']
        lines += ['Icon("i%d")' % n for n in range(156)]
        with self.assertRaises(SystemExit):
            gen.read_catalog(self.catalog(",\n".join(lines)))


class CppListTest(unittest.TestCase):
    """The client's C++ list of the catalog (client/phi_icons.generated.h): what the
    agent's spaces.create / spaces.update check an icon name against."""

    def test_the_cpp_list_carries_label_slug_and_legacy_number(self):
        text = gen.cpp_list([("mail", "mail", 47), ("?", "question-mark", None),
                             ('"', "quote", None), ("\\", "backslash", None)])
        self.assertIn('{"mail", "mail", 47},', text)
        self.assertIn('{"?", "question-mark", 0},', text)
        self.assertIn('{"\\"", "quote", 0},', text)
        self.assertIn('{"\\\\", "backslash", 0},', text)
        self.assertIn("std::array<PhiIconEntry, 4> kPhiIcons", text)
        self.assertIn("#ifndef CLIENT_PHI_ICONS_GENERATED_H_", text)

    def test_the_committed_cpp_list_is_the_pages_list(self):
        # Runs in every --check (tools/*_test.py): the client's list and the page's
        # list (the manifest the page test guards) name the same icons.
        cpp = gen.read_cpp_list(gen.CPP_OUT)
        with open(gen.MANIFEST_OUT, encoding="utf-8") as f:
            icons = json.load(f)["icons"]
        self.assertEqual(len(cpp), gen.EXPECTED_COUNT)
        self.assertEqual(len(cpp), len(icons))
        self.assertEqual(sorted((label, slug, legacy) for label, slug, legacy in cpp),
                         sorted((i["label"], i["id"], i.get("legacy")) for i in icons))

    def test_read_cpp_list_reads_what_cpp_list_writes(self):
        icons = [("mail", "mail", 47), ('"', "quote", None), ("\\", "backslash", None)]
        with tempfile.NamedTemporaryFile("w", suffix=".h", delete=False) as f:
            f.write(gen.cpp_list(icons))
        self.addCleanup(os.unlink, f.name)
        self.assertEqual(gen.read_cpp_list(f.name), icons)


class HeaderTest(unittest.TestCase):
    def test_generated_files_carry_the_license_header(self):
        texts = [gen.cpp_list([])]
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
