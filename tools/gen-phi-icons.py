#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Writes the 158 Phi icons of the page and the client from a checkout of the Mac client.

  gen-phi-icons.py --mac <phibrowser-mac checkout>           write the files
  gen-phi-icons.py --mac <phibrowser-mac checkout> --check   compare, write nothing

The Mac client's catalog (Sources/UserInterface/Common/IconPicker/
PhiIconCatalog.swift, `Icon("mail")` ...) names the icons; each one is the
light SVG of Resources/Assets.xcassets/icons/phi-icon-<slug>.imageset. The
checkout must be at MAC_COMMIT. The result is committed:

  ui/src/app/phi-icons.generated.ts    the shapes, drawn in currentColor
  ui/src/app/phi-icons.manifest.json   the Mac commit and the sha256 of each source file
  client/phi_icons.generated.h         the catalog for the client (label, slug, legacy
                                       number): the agent's Space icon check

The build and the page never read the Mac repository and never use the
network; this tool runs only when the set or the pinned commit changes.
`--check` is the manual re-check against a checkout; the test that runs in
every build (ui/src/app/phi-icons.test.ts) compares the committed files with
the expected 158 names and with each other, and tools/gen_phi_icons_test.py compares
the client's list with the page's.
"""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from xml.etree import ElementTree

# The Mac commit the icons were taken at (739fd939 "redraw the icon picker with
# Heroicons v2 mini and add 70 icons" and what followed, 2026-11-28).
MAC_COMMIT = "adb9b2090c28f107d4a44985dc91b8d2d2b5b722"
CATALOG = "Sources/UserInterface/Common/IconPicker/PhiIconCatalog.swift"
ICON_DIR = "Resources/Assets.xcassets/icons"
EXPECTED_COUNT = 158

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TS_OUT = os.path.join(REPO, "ui", "src", "app", "phi-icons.generated.ts")
MANIFEST_OUT = os.path.join(REPO, "ui", "src", "app", "phi-icons.manifest.json")
CPP_OUT = os.path.join(REPO, "client", "phi_icons.generated.h")
CPP_ENTRY_RE = re.compile(r'^    \{"((?:[^"\\]|\\.)*)", "([^"]*)", (\d+)\},$', re.M)

ICON_RE = re.compile(r'^\s*Icon\("((?:[^"\\]|\\.)*)"(?:,\s*assetSlug:\s*"([^"]*)")?'
                     r'(?:,\s*legacyNumber:\s*(\d+))?\)', re.M)
# Figma's 16 px glyph centred in the 20 px box; 48 of the icons have it.
GROUP_TRANSFORM = "translate(2 2) scale(0.8)"


def fail(message):
    print("gen-phi-icons: " + message, file=sys.stderr)
    sys.exit(1)


def read_catalog(mac):
    """[(label, slug, legacy)] in the catalog's order. `label` is Figma's name ("mail",
    "A", "?"); `legacy` is the number of the older releases' "phi-icon-<n>" (PhiIconCatalog
    `legacyNumber`), None for an icon that has none."""
    path = os.path.join(mac, CATALOG)
    try:
        text = open(path, encoding="utf-8").read()
    except OSError as error:
        fail("cannot read %s: %s" % (path, error))
    start = text.find("static let all: [Icon] = [")
    end = text.find("static let allIds", start)
    if start < 0 or end < 0:
        fail("the catalog's `all` list was not found in " + path)
    icons = []
    for match in ICON_RE.finditer(text[start:end]):
        label = match.group(1).replace('\\"', '"').replace("\\\\", "\\")
        legacy = int(match.group(3)) if match.group(3) else None
        icons.append((label, match.group(2) or label, legacy))
    if len(icons) != EXPECTED_COUNT:
        fail("the catalog has %d icons, expected %d" % (len(icons), EXPECTED_COUNT))
    if len({slug for _, slug, _ in icons}) != EXPECTED_COUNT:
        fail("the catalog has a repeated icon name")
    numbers = [legacy for _, _, legacy in icons if legacy is not None]
    if len(set(numbers)) != len(numbers):
        fail("the catalog has a repeated legacy number")
    return icons


def shape_of(svg_path):
    """({"scaled": bool, "paths": [{"d", "evenodd"}]}, sha256) of one light SVG.

    The page builds the SVG from this data (the page runs under Trusted Types,
    which forbids HTML strings). Only what the 158 icons use is accepted: paths
    filled black (drawn in currentColor), with an optional even-odd rule, either
    directly under the svg or all inside one group with the transform of
    GROUP_TRANSFORM (Figma's 16 px glyph centred in 20).
    """
    data = open(svg_path, "rb").read()
    try:
        root = ElementTree.fromstring(data.decode("utf-8"))
    except (ElementTree.ParseError, UnicodeDecodeError) as error:
        fail("%s: %s" % (svg_path, error))
    svg = "{http://www.w3.org/2000/svg}"
    if (root.tag != svg + "svg" or root.attrib.get("width") != "20" or
            root.attrib.get("height") != "20" or
            root.attrib.get("viewBox") != "0 0 20 20"):
        fail("%s is not the 20x20 SVG shape this tool knows" % svg_path)
    children = list(root)
    scaled = False
    if len(children) == 1 and children[0].tag == svg + "g":
        group = children[0]
        if group.attrib != {"transform": GROUP_TRANSFORM}:
            fail("%s: a group this tool does not know: %r" % (svg_path, group.attrib))
        scaled = True
        children = list(group)
    paths = []
    for child in children:
        attrs = dict(child.attrib)
        if child.tag != svg + "path" or len(child) != 0 or "d" not in attrs:
            fail("%s: an element this tool does not carry: %s" % (svg_path, child.tag))
        if attrs.pop("fill", None) != "black":
            fail("%s: expected the light SVG (fill black)" % svg_path)
        evenodd = attrs.pop("fill-rule", None) == "evenodd"
        if (attrs.pop("clip-rule", None) == "evenodd") != evenodd:
            fail("%s: fill-rule and clip-rule differ" % svg_path)
        path = attrs.pop("d")
        if attrs:
            fail("%s: a path attribute this tool does not know: %s" % (svg_path, sorted(attrs)))
        paths.append({"d": path, "evenodd": evenodd})
    if not paths:
        fail("%s has no path" % svg_path)
    return {"scaled": scaled, "paths": paths}, hashlib.sha256(data).hexdigest()


def cpp_string(text):
    return '"%s"' % text.replace("\\", "\\\\").replace('"', '\\"')


def cpp_list(icons):
    """The client's header for [(label, slug, legacy)]: one entry per line, 0 for no
    legacy number (Mac's numbers start at 1)."""
    lines = ["// Copyright 2026 Phinomenon Inc.",
             "// Licensed under the Apache License, Version 2.0; see the LICENSE file.",
             "",
             "// Generated by tools/gen-phi-icons.py from the Mac client at",
             "// %s." % MAC_COMMIT,
             "// Do not edit. Mac PhiIconCatalog.all: the label (Icon.name), the slug (the",
             "// asset name after `phi-icon-`) and the legacy number (the n of the older",
             "// releases' `phi-icon-<n>`, 0 for none). The page's list is",
             "// ui/src/app/phi-icons.generated.ts; tools/gen_phi_icons_test.py keeps the two",
             "// the same.", "",
             "#ifndef CLIENT_PHI_ICONS_GENERATED_H_",
             "#define CLIENT_PHI_ICONS_GENERATED_H_", "",
             "#include <array>", "",
             "namespace phi_client {", "",
             "struct PhiIconEntry {",
             "  const char* label;",
             "  const char* slug;",
             "  int legacy;",
             "};", "",
             "// clang-format off",
             "inline constexpr std::array<PhiIconEntry, %d> kPhiIcons = {{" % len(icons)]
    for label, slug, legacy in icons:
        lines.append("    {%s, %s, %d}," % (cpp_string(label), cpp_string(slug), legacy or 0))
    lines += ["}};", "// clang-format on", "", "}  // namespace phi_client", "",
              "#endif  // CLIENT_PHI_ICONS_GENERATED_H_"]
    return "\n".join(lines) + "\n"


def read_cpp_list(path):
    """[(label, slug, legacy)] of a header cpp_list wrote."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    return [(re.sub(r"\\(.)", r"\1", label), slug, int(legacy) or None)
            for label, slug, legacy in CPP_ENTRY_RE.findall(text)]


def build(mac):
    commit = subprocess.run(["git", "-C", mac, "rev-parse", "HEAD"], capture_output=True,
                            text=True, check=False).stdout.strip()
    if commit != MAC_COMMIT:
        fail("the Mac checkout is at %r, the icons are pinned to %s" % (commit, MAC_COMMIT))
    entries = []
    icons = read_catalog(mac)
    for label, slug, legacy in icons:
        source = os.path.join(mac, ICON_DIR, "phi-icon-%s.imageset" % slug,
                              "phi-icon-%s.svg" % slug)
        if not os.path.isfile(source):
            fail("missing " + source)
        shape, digest = shape_of(source)
        entries.append({"id": slug, "label": label, "legacy": legacy, "sha256": digest,
                        "shape": shape})
    ts = ["// Copyright 2026 Phinomenon Inc.",
          "// Licensed under the Apache License, Version 2.0; see the LICENSE file.",
          "",
          "// Generated by tools/gen-phi-icons.py from the Mac client at %s." % MAC_COMMIT,
          "// Do not edit. `id` is the name after `phi:phi-icon-`; the paths are drawn in",
          "// currentColor in a 20 box, `scaled` inside translate(2 2) scale(0.8).",
          "", "export interface PhiIconPath {",
          "  readonly d: string;", "  readonly evenodd: boolean;", "}", "",
          "export interface PhiIconShape {",
          "  readonly id: string;", "  readonly label: string;",
          "  /** The n of the older releases' `phi:phi-icon-<n>`, when the icon has one. */",
          "  readonly legacy?: number;",
          "  readonly scaled: boolean;", "  readonly paths: readonly PhiIconPath[];",
          "}", "", "export const PHI_ICONS: readonly PhiIconShape[] = ["]
    for entry in entries:
        paths = ", ".join("{ d: %s, evenodd: %s }" % (
            json.dumps(p["d"]), "true" if p["evenodd"] else "false")
            for p in entry["shape"]["paths"])
        legacy = "" if entry["legacy"] is None else " legacy: %d," % entry["legacy"]
        ts.append("  { id: %s, label: %s,%s scaled: %s, paths: [%s] }," % (
            json.dumps(entry["id"]), json.dumps(entry["label"]), legacy,
            "true" if entry["shape"]["scaled"] else "false", paths))
    ts.append("];")
    manifest = {
        "mac_commit": MAC_COMMIT,
        "catalog": CATALOG,
        "icons": [dict({"id": e["id"], "label": e["label"]},
                       **({} if e["legacy"] is None else {"legacy": e["legacy"]}),
                       sha256=e["sha256"]) for e in entries],
    }
    return {TS_OUT: "\n".join(ts) + "\n", MANIFEST_OUT: json.dumps(manifest, indent=2) + "\n",
            CPP_OUT: cpp_list(icons)}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--mac", required=True, help="a phibrowser-mac checkout")
    parser.add_argument("--check", action="store_true",
                        help="compare the committed files with the checkout; write nothing")
    args = parser.parse_args()
    outputs = build(args.mac)
    if args.check:
        for path, text in outputs.items():
            try:
                same = open(path, encoding="utf-8").read() == text
            except OSError:
                same = False
            if not same:
                fail("%s differs from the Mac checkout; run without --check"
                     % os.path.relpath(path, REPO))
        print("gen-phi-icons: the committed icons match the Mac checkout at " + MAC_COMMIT)
        return
    for path, text in outputs.items():
        with open(path, "w", encoding="utf-8") as out:
            out.write(text)
    print("gen-phi-icons: wrote %d icons" % EXPECTED_COUNT)


if __name__ == "__main__":
    main()
