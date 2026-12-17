#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of desktop_entry.py. Run: python3 tools/desktop_entry_test.py

Where each expectation comes from:
- Mac: Configs/Release.xcconfig:5 (PRODUCT_NAME = Phi) and
  Configs/Release-Canary.xcconfig:5 (Phi Canary), phibrowser-mac a3e51aed;
  the menu shows "Phi".
- Chromium's template chrome/installer/linux/common/desktop.template:1-3,
  6, 108-114 (GenericName, StartupNotify, Terminal, Type, Categories).
- Mac: PhiBrowser-Info.plist (phibrowser-mac d908843d), as Mac:
  CFBundleDocumentTypes, lines 16-142 (fifteen file types, role Viewer),
  and CFBundleURLTypes, lines 143-153 (the http and https schemes): html,
  xhtml and the two schemes first, then Mac's other types.
- Linux-differs, in part: GNOME offered Phi as the Music and the Video
  application. Mac's audio, video and text types are left out (audio/ogg,
  video/ogg, video/webm, text/plain, text/javascript; none of them is in
  Chromium's template, chrome/installer/linux/common/desktop.template:115); the web pages, the
  image types, pdf, mhtml and the two schemes stay.
- Choice (no Mac counterpart):
  x-scheme-handler/about and x-scheme-handler/unknown come last.
  "xdg-settings set default-web-browser" asks for text/html and these
  four schemes (xdg-utils 1.1.3 /usr/bin/xdg-settings:871-872,
  1041-1042); for a type our file lacks, fix_local_desktop_file
  (:558-591) moves MimeType to the end of the file, into the last
  Desktop Action group, and sleeps 4 seconds.
- Choice: the MIME name chosen for each Mac type, each
  found in the shared MIME database under its own name, not an alias
  (/usr/share/mime/types, shared-mime-info 2.4): public.xhtml
  application/xhtml+xml, public.html text/html, public.png image/png,
  com.adobe.pdf application/pdf, com.compuserve.gif image/gif,
  public.jpeg image/jpeg, org.ietf.mhtml application/x-mimearchive,
  public.svg-image image/svg+xml, org.webmproject.webp image/webp,
  public.avif image/avif.
- Choice: the names, the Exec placeholder, Icon and StartupWMClass = the
  base name.
- The two Actions: Mac's Dock menu has New Window and New
  Incognito Window (framework 0cbc127f36c38
  chrome/browser/phinomenon/phi_app_bridge/phi_app_controller_mac.mm:
  2571-2626, run at :2172-2194); Chromium's template names them
  new-window and new-private-window, "New Window" and "New Incognito
  Window" (desktop.template:116-120, 173-174). Their Exec is the main entry's
  without %U plus --new-window or --incognito (the real binary does what
  the Dock items do with each).
"""

import hashlib
import os
import re
import struct
import sys
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import desktop_entry  # noqa: E402

GROUP = re.compile(r"^\[[^\[\]]+\]$")
KEY_VALUE = re.compile(r"^[A-Za-z0-9-]+=.*$")
REQUIRED = ("Type", "Name", "Exec")
# The four first, then one per other Mac document type, in the plist's
# order, without the audio, video and text types (see the module
# docstring), then the about and unknown schemes.
MIME_TYPES = [
    "text/html", "application/xhtml+xml", "x-scheme-handler/http",
    "x-scheme-handler/https", "image/png", "application/pdf", "image/gif",
    "image/jpeg", "application/x-mimearchive", "image/svg+xml",
    "image/webp", "image/avif", "x-scheme-handler/about",
    "x-scheme-handler/unknown"]
# Left out: no audio, video or plain text player is offered.
NOT_MIME_TYPES = ["audio/ogg", "video/ogg", "video/webm", "text/plain",
                  "text/javascript"]


def groups(text):
    """{group header: {key: value}}, in the file's order; fails on a line
    that is neither a group header nor Key=Value (blank lines and comments
    pass), on a key twice in one group and on a group twice."""
    found = {}
    group = None
    for line in text.split("\n")[:-1]:
        if not line or line.startswith("#"):
            continue
        if GROUP.match(line):
            if line in found:
                raise AssertionError("group twice: %s" % line)
            group = line
            found[group] = {}
            continue
        if not KEY_VALUE.match(line):
            raise AssertionError("not Key=Value: %r" % line)
        key, value = line.split("=", 1)
        if group is not None:
            if key in found[group]:
                raise AssertionError("key twice: %s" % key)
            found[group][key] = value
    return found


def entries(text):
    """{key: value} of the [Desktop Entry] group (see groups)."""
    return groups(text).get("[Desktop Entry]", {})


def action_problems(text):
    """The Desktop Entry Specification's rules for Actions: every action
    named in Actions has a [Desktop Action <name>] group with Name and Exec,
    and there is no such group that Actions does not name."""
    found = groups(text)
    named = [a for a in entries(text).get("Actions", "").split(";") if a]
    problems = []
    for action in named:
        keys = found.get("[Desktop Action %s]" % action)
        if keys is None:
            problems.append("no group for %s" % action)
        elif "Name" not in keys or "Exec" not in keys:
            problems.append("%s lacks Name or Exec" % action)
    for header in found:
        if header.startswith("[Desktop Action ") and \
                header[len("[Desktop Action "):-1] not in named:
            problems.append("%s is not in Actions" % header)
    return problems


def syntax_problems(text):
    """What desktop-file-validate would refuse first, as far as this
    machine can check without it: the first line is the group header, every
    line is Key=Value or a header, the required keys are there, all ASCII,
    the file ends in one newline."""
    problems = []
    if not text.startswith("[Desktop Entry]\n"):
        problems.append("does not start with [Desktop Entry]")
    if not text.endswith("\n") or text.endswith("\n\n"):
        problems.append("does not end in exactly one newline")
    try:
        text.encode("ascii")
    except UnicodeEncodeError:
        problems.append("not ASCII")
    try:
        found = entries(text)
    except AssertionError as error:
        problems.append(str(error))
        found = {}
    for key in REQUIRED:
        if key not in found:
            problems.append("no %s" % key)
    return problems


class EntryTest(unittest.TestCase):
    def test_every_key_of_the_release_entry(self):
        self.assertEqual({
            "Version": "1.0",
            "Name": "Phi",
            "GenericName": "Web Browser",
            "Exec": desktop_entry.LAUNCHER_PLACEHOLDER + " %U",
            "StartupNotify": "true",
            "StartupWMClass": "phi-browser",
            "Terminal": "false",
            "Icon": "phi-browser",
            "Type": "Application",
            "Categories": "Network;WebBrowser;",
            "MimeType": ";".join(MIME_TYPES) + ";",
            "Actions": "new-window;new-private-window;",
        }, entries(desktop_entry.entry_text("release")))

    def test_mime_types_old_four_then_macs_others_then_xdg_schemes(self):
        for channel in ("release", "canary"):
            value = entries(desktop_entry.entry_text(channel))["MimeType"]
            self.assertTrue(value.endswith(";"), value)
            names = value[:-1].split(";")
            self.assertEqual(MIME_TYPES, names)
            self.assertEqual(len(MIME_TYPES), len(set(names)))

    def test_no_audio_video_or_text_type_is_claimed(self):
        # GNOME must not offer Phi as the Music or Video application.
        for channel in ("release", "canary"):
            value = entries(desktop_entry.entry_text(channel))["MimeType"]
            names = value[:-1].split(";")
            self.assertEqual([], [n for n in names if n in NOT_MIME_TYPES])
            self.assertEqual([], [n for n in names if
                                  n.startswith(("audio/", "video/"))])

    def test_the_canary_entry_differs_in_name_icon_and_class_only(self):
        release = entries(desktop_entry.entry_text("release"))
        canary = entries(desktop_entry.entry_text("canary"))
        self.assertEqual("Phi Canary", canary["Name"])
        self.assertEqual("phi-browser-canary", canary["Icon"])
        self.assertEqual("phi-browser-canary", canary["StartupWMClass"])
        differ = sorted(k for k in release if release[k] != canary.get(k))
        self.assertEqual(["Icon", "Name", "StartupWMClass"], differ)
        self.assertEqual(sorted(release), sorted(canary))

    def test_the_placeholder_is_the_whole_program_part_of_exec(self):
        self.assertEqual("@@PHI_LAUNCHER@@",
                         desktop_entry.LAUNCHER_PLACEHOLDER)
        for channel in ("release", "canary"):
            text = desktop_entry.entry_text(channel)
            self.assertEqual(3, text.count("@@PHI_LAUNCHER@@"), channel)
            self.assertEqual(3, text.count("\nExec=@@PHI_LAUNCHER@@"))
            self.assertIn("\nExec=@@PHI_LAUNCHER@@ %U\n", text)

    def test_the_two_actions_are_macs_dock_items(self):
        for channel in ("release", "canary"):
            text = desktop_entry.entry_text(channel)
            self.assertEqual([
                "[Desktop Entry]",
                "[Desktop Action new-window]",
                "[Desktop Action new-private-window]",
            ], list(groups(text)))
            self.assertEqual({
                "Name": "New Window",
                "Exec": "@@PHI_LAUNCHER@@ --new-window",
            }, groups(text)["[Desktop Action new-window]"])
            self.assertEqual({
                "Name": "New Incognito Window",
                "Exec": "@@PHI_LAUNCHER@@ --incognito",
            }, groups(text)["[Desktop Action new-private-window]"])
            self.assertEqual([], action_problems(text))

    def test_the_action_check_sees_what_it_is_meant_to_see(self):
        good = desktop_entry.entry_text("release")
        for bad in (
                good.replace("Actions=new-window;", "Actions="),
                good.replace("Actions=new-window;new-private-window;",
                             "Actions=new-window;new-private-window;x;"),
                good.replace("Name=New Window\n", ""),
                good.replace("Exec=@@PHI_LAUNCHER@@ --incognito\n", "")):
            self.assertNotEqual([], action_problems(bad), bad)

    def test_both_entries_pass_the_syntax_check(self):
        for channel in ("release", "canary"):
            with self.subTest(channel=channel):
                self.assertEqual([], syntax_problems(
                    desktop_entry.entry_text(channel)))

    def test_the_syntax_check_sees_what_it_is_meant_to_see(self):
        good = desktop_entry.entry_text("release")
        for bad in ("Name=Phi\n" + good, good + "\n", good + "Bad line\n",
                    good.replace("Type=Application\n", ""),
                    good.replace("Name=Phi\n", "Name=Ph\u00ef\n"),
                    good.replace("Version=1.0\n", "Version=1.0\nName=A\n"),
                    good + "[Desktop Entry]\n"):
            self.assertNotEqual([], syntax_problems(bad), bad)

    def test_the_file_and_icon_names_follow_the_launchers_desktop_name(self):
        self.assertEqual("phi-browser.desktop",
                         desktop_entry.entry_file_name("release"))
        self.assertEqual("phi-browser-canary.desktop",
                         desktop_entry.entry_file_name("canary"))
        self.assertEqual("phi-browser", desktop_entry.base_name("release"))
        self.assertEqual("phi-browser-canary",
                         desktop_entry.base_name("canary"))

    def test_an_unknown_channel_is_refused(self):
        with self.assertRaises(KeyError):
            desktop_entry.entry_text("beta")


class IconTest(unittest.TestCase):
    def test_the_icons_from_the_repository_and_where_they_go(self):
        self.assertEqual([
            ("tools/icons/product_logo_16.png",
             "hicolor/16x16/apps/phi-browser.png"),
            ("tools/icons/product_logo_24.png",
             "hicolor/24x24/apps/phi-browser.png"),
            ("tools/icons/product_logo_32.png",
             "hicolor/32x32/apps/phi-browser.png"),
            ("tools/icons/product_logo_48.png",
             "hicolor/48x48/apps/phi-browser.png"),
            ("tools/icons/product_logo_64.png",
             "hicolor/64x64/apps/phi-browser.png"),
            ("tools/icons/product_logo_96.png",
             "hicolor/96x96/apps/phi-browser.png"),
            ("tools/icons/product_logo_128.png",
             "hicolor/128x128/apps/phi-browser.png"),
            ("tools/icons/product_logo_256.png",
             "hicolor/256x256/apps/phi-browser.png"),
            ("tools/icons/product_logo.svg",
             "hicolor/scalable/apps/phi-browser.svg"),
        ], desktop_entry.icons("release"))

    def test_canary_icons_have_the_canary_name_and_the_same_picture(self):
        release = desktop_entry.icons("release")
        canary = desktop_entry.icons("canary")
        self.assertEqual([s for s, _ in release], [s for s, _ in canary])
        self.assertEqual([t.replace("phi-browser.", "phi-browser-canary.")
                          for _, t in release], [t for _, t in canary])


class IconFilesTest(unittest.TestCase):
    """The files the package copies, as they are committed."""

    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    def path(self, source):
        return os.path.join(self.ROOT, source)

    def test_every_icon_file_is_in_the_repository(self):
        for source, _ in desktop_entry.icons("release"):
            self.assertTrue(os.path.isfile(self.path(source)), source)

    def test_each_png_has_the_size_its_name_says(self):
        for source, rel in desktop_entry.icons("release"):
            if not source.endswith(".png"):
                continue
            size = int(rel.split("/")[1].split("x")[0])
            with open(self.path(source), "rb") as f:
                head = f.read(24)
            self.assertEqual(b"\x89PNG\r\n\x1a\n", head[:8], source)
            self.assertEqual((size, size),
                             struct.unpack(">II", head[16:24]), source)

    def test_the_48_pixel_picture_is_the_one_that_was_chosen(self):
        # A deliberate pin: a different picture is a decision, not a drift.
        with open(self.path("tools/icons/product_logo_48.png"), "rb") as f:
            digest = hashlib.sha256(f.read()).hexdigest()
        self.assertEqual(
            "3b5ca0a740430c713316209fc838994fa6b5fb0845d47a417b2b89291022d406",
            digest)

    def test_the_svg_has_no_pixel_snapping_shape_rendering(self):
        with open(self.path("tools/icons/product_logo.svg")) as f:
            text = f.read()
        self.assertNotIn("crispEdges", text)
        self.assertIn("<svg", text)


if __name__ == "__main__":
    unittest.main()
