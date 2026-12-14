#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of verify_scope.py. Run: python3 tools/verify_scope_test.py

Each test writes a small feature map to a temporary directory; the range
tests use a small git repository standing in for the client.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

import verify_scope

# The scenario map is in the optional directory .claude/: the cases that read
# it skip without it.
HAS_MAP = os.path.isdir(verify_scope.FEATURES_DIR)
NO_MAP = "no scenario map (.claude/ is not in this checkout)"

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))

README = """# Map

## Features

- [One](./one.md)
- [Two](./two.md)
- [Three](./three.md)

## Core set

- `one`: always.

## Smoke set

- `two`

## Run everything when these change

- `client:tools/verify.py`
- `framework:chrome/browser/sessions/**`

## Changes nothing in the binary

- `client:**/*_test.py`
- `client:README.md`

## Areas of files

- `client:client/phi_shell.*` one

## Narrow by function

- `client:client/phi_shell.*|client:client/phi_other.*#Quit*,Close*` one, two
"""

EMPTY_README = README.replace("- `one`: always.\n", "").replace(
    "## Smoke set\n\n- `two`\n\n", "").replace(
    "- `client:client/phi_shell.*|client:client/phi_other.*#Quit*,Close*` "
    "one, two\n", "").replace(
    "## Areas of files\n\n- `client:client/phi_shell.*` one\n\n", "")


def feature(*patterns):
    return ("# Title\n\n## Depends on\n\nSome prose with `not:a-pattern` in "
            "it.\n\n" + "".join("- `%s` why\n" % p for p in patterns) +
            "\n## Gotchas\n\n- `client:not/in/depends/**`\n")


class ScopeTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.write("README.md", README)
        self.write("one.md", feature("client:client/phi_shell.*"))
        self.write("two.md", feature("client:ui/src/app/**",
                                     "framework:chrome/**/linux_shell/*.cc"))
        self.write("three.md", feature("client:client/**"))

    def write(self, name, text):
        with open(os.path.join(self.dir, name), "w", encoding="utf-8") as f:
            f.write(text)

    def scope(self, *changed):
        return verify_scope.scope(verify_scope.load_map(self.dir),
                                  list(changed))

    def test_the_map_is_read_from_the_feature_files(self):
        loaded = verify_scope.load_map(self.dir)
        self.assertEqual(["one"], loaded.core)
        self.assertEqual(["client:tools/verify.py",
                          "framework:chrome/browser/sessions/**"],
                         loaded.everything)
        self.assertEqual(["two"], loaded.smoke)
        self.assertEqual(["client:**/*_test.py", "client:README.md"],
                         loaded.ignored)
        self.assertEqual([(["client:client/phi_shell.*",
                            "client:client/phi_other.*"], ["Quit*", "Close*"],
                           ["one", "two"])], loaded.narrow)
        self.assertEqual([("client:client/phi_shell.*", ["one"])],
                         loaded.areas)
        self.assertEqual({"one": ["client:client/phi_shell.*"],
                          "two": ["client:ui/src/app/**",
                                  "framework:chrome/**/linux_shell/*.cc"],
                          "three": ["client:client/**"]}, loaded.depends)

    def test_no_change_gives_the_core_set(self):
        result = self.scope()
        self.assertEqual(["one"], result.features)
        self.assertEqual({"one": ["core"]}, result.reasons)

    def test_a_change_adds_the_features_that_depend_on_it(self):
        result = self.scope("client:ui/src/app/deep/Toolbar.tsx")
        self.assertEqual(["one", "two"], result.features)
        self.assertEqual(["smoke", "client:ui/src/app/deep/Toolbar.tsx"],
                         result.reasons["two"])
        self.assertEqual([], result.unmatched)

    def test_a_star_stays_inside_one_path_segment(self):
        self.assertEqual(
            ["one", "two"],
            self.scope("framework:chrome/browser/x/linux_shell/a.cc").features)
        deep = self.scope("framework:chrome/browser/linux_shell/deep/a.cc")
        self.assertEqual(["framework:chrome/browser/linux_shell/deep/a.cc"],
                         deep.unmatched)

    def test_the_repository_prefix_must_match(self):
        result = self.scope("framework:client/phi_shell.cc")
        self.assertEqual(["framework:client/phi_shell.cc"], result.unmatched)

    def test_a_core_feature_also_names_the_change_that_hit_it(self):
        result = self.scope("client:client/phi_shell.cc")
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual(["core", "client:client/phi_shell.cc"],
                         result.reasons["one"])

    def test_a_shared_file_means_every_feature(self):
        changed = "framework:chrome/browser/sessions/session_service.cc"
        result = self.scope(changed)
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual([changed], result.everything)

    def test_a_file_no_rule_matches_selects_everything_and_says_so(self):
        result = self.scope("client:other/thing.cc")
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual(["client:other/thing.cc"], result.unmatched)
        self.assertIn("no rule matches", result.reasons["two"][-1])

    def test_a_file_that_changes_nothing_in_the_binary_selects_nothing(self):
        result = self.scope("client:README.md", "client:tools/a_test.py")
        self.assertEqual(["one"], result.features)  # The core set only.
        self.assertEqual({"one": ["core"]}, result.reasons)
        self.assertEqual(["client:README.md", "client:tools/a_test.py"],
                         result.ignored)
        self.assertEqual([], result.unmatched)

    def test_an_ordinary_change_adds_the_smoke_set(self):
        result = self.scope("client:client/phi_shell.cc")
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual(["smoke"], result.reasons["two"])

    def test_a_smoke_feature_is_named_by_the_change_too(self):
        result = self.scope("client:ui/src/app/a.tsx")
        self.assertEqual(["smoke", "client:ui/src/app/a.tsx"],
                         result.reasons["two"])

    def test_the_smoke_set_must_name_features(self):
        self.write("README.md", README.replace("- `two`\n\n## Run",
                                               "- `nope`\n\n## Run"))
        with self.assertRaises(ValueError):
            verify_scope.load_map(self.dir)

    def test_a_feature_names_its_drive_file_and_the_helpers_it_imports(self):
        self.write("one.py", "import helper_a\nfrom helper_b import x\n"
                   "import os\n")
        self.write("helper_a.py", "import helper_c\n")
        self.write("helper_b.py", "")
        self.write("helper_c.py", "")
        loaded = verify_scope.load_map(self.dir)
        own = [p for p in loaded.depends["one"] if "features/" in p]
        self.assertEqual(
            sorted("client:" + verify_scope.FEATURES_REL + n + ".py" for n in
                   ("helper_a", "helper_b", "helper_c", "one")), sorted(own))
        result = self.scope("client:" + verify_scope.FEATURES_REL +
                            "helper_c.py")
        self.assertEqual(["one", "two"], result.features)

    def test_framework_lock_is_covered_by_a_framework_range(self):
        plain = verify_scope.scope(verify_scope.load_map(self.dir),
                                   ["client:framework.lock"])
        self.assertEqual(["client:framework.lock"], plain.unmatched)
        covered = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:framework.lock"],
            {"client:framework.lock": [["commit"]]}, framework_covered=True)
        self.assertEqual(["one"], covered.features)  # The core set only.
        self.assertEqual(["client:framework.lock"], covered.ignored)

    def test_functions_narrow_a_file_to_the_features_of_their_rule(self):
        hunks = {"client:client/phi_shell.cc": [["QuitNow"], ["CloseAll"]]}
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            hunks)
        self.assertEqual(["one", "two"], result.features)
        self.assertNotIn("three", result.reasons)
        self.assertEqual([], result.unmatched)

    def test_an_unplaced_function_selects_the_files_area_not_the_whole_list(
            self):
        hunks = {"client:client/phi_shell.cc": [["QuitNow"], ["Other"]]}
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            hunks)
        # QuitNow -> one, two; Other is unplaced -> the area: one. Not three.
        self.assertEqual(["one", "two"], result.features)
        self.assertEqual(["client:client/phi_shell.cc::Other"],
                         result.unplaced)
        self.assertEqual([], result.unmatched)

    def test_an_unplaced_function_in_a_file_without_an_area_takes_its_list(
            self):
        hunks = {"client:client/phi_other.cc": [["Other"]]}
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_other.cc"],
            hunks)
        self.assertEqual(["one", "three", "two"], result.features)  # +smoke
        self.assertEqual(["client:client/phi_other.cc::Other"],
                         result.unplaced)

    def test_a_narrow_rule_beats_the_run_everything_list(self):
        self.write("README.md", README.replace(
            "- `client:tools/verify.py`\n",
            "- `client:tools/verify.py`\n- `client:client/phi_shell.*`\n"))
        hunks = {"client:client/phi_shell.cc": [["QuitNow"]]}
        narrow = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            hunks)
        self.assertEqual(["one", "two"], narrow.features)
        self.assertEqual([], narrow.everything)
        whole = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            {"client:client/phi_shell.cc": [[]]})
        self.assertEqual(["one", "three", "two"], whole.features)
        self.assertEqual(["client:client/phi_shell.cc"], whole.everything)

    def test_a_pattern_for_a_source_also_covers_its_header(self):
        self.write("one.md", feature("client:client/phi_shell.cc"))
        self.assertEqual(
            ["core", "client:client/phi_shell.h"],
            self.scope("client:client/phi_shell.h").reasons["one"])
        self.assertEqual(
            ["core"], self.scope("client:ui/src/app/a.h").reasons["one"])

    def test_files_by_feature_adds_to_the_features_lists(self):
        self.write("README.md", README.replace(
            "## Narrow by function", "## Files by feature\n\n"
            "- `client:other/**` two\n\n## Narrow by function"))
        result = self.scope("client:other/x.cc")
        self.assertEqual(["one", "two"], result.features)
        self.assertEqual([], result.unmatched)

    def test_a_shared_abi_bump_in_the_lock_selects_everything(self):
        lock = "client:framework.lock"
        hunks = {lock: [["commit", "abi_version"]]}
        result = verify_scope.scope(verify_scope.load_map(self.dir), [lock],
                                    hunks, framework_covered=True)
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual([lock], result.everything)

    def test_the_shell_interface_bump_in_the_lock_does_not(self):
        lock = "client:framework.lock"
        hunks = {lock: [["commit", "linux_shell_abi_version"]]}
        result = verify_scope.scope(verify_scope.load_map(self.dir), [lock],
                                    hunks, framework_covered=True)
        self.assertEqual(["one"], result.features)

    def test_a_lock_key_that_picks_the_browser_is_not_ignored(self):
        lock = "client:framework.lock"
        for keys in (["gn_out"], ["chromium_src"], []):
            result = verify_scope.scope(
                verify_scope.load_map(self.dir), [lock], {lock: [keys]},
                framework_covered=True)
            self.assertEqual(["one", "three", "two"], result.features, keys)

    def test_a_new_commit_in_the_checkout_description_is_covered(self):
        path = "client:.claude/framework-checkout.json"
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), [path],
            {path: [["commit"]]}, framework_covered=True)
        self.assertEqual([path], result.ignored)
        for keys, covered in ((["gn_out"], True), (["commit"], False)):
            result = verify_scope.scope(
                verify_scope.load_map(self.dir), [path], {path: [keys]},
                framework_covered=covered)
            self.assertEqual([], result.ignored, keys)

    def test_a_lock_change_without_a_new_commit_or_the_shared_abi_is_ignored(
            self):
        lock = "client:framework.lock"
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), [lock],
            {lock: [["linux_shell_abi_version"]]})
        self.assertEqual(["one"], result.features)
        self.assertEqual([lock], result.ignored)

    def test_a_file_with_an_area_and_no_other_rule_takes_the_area(self):
        result = self.scope("client:client/phi_shell.h")
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual([], result.unmatched)

    def test_a_rule_for_every_feature_selects_every_feature(self):
        self.write("README.md", README.replace(
            "## Narrow by function\n\n", "## Narrow by function\n\n"
            "- `client:client/phi_shell.*#kWidth*` *\n"))
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            {"client:client/phi_shell.cc": [["kWidthOfWindow"]]})
        self.assertEqual(["one", "three", "two"], result.features)
        self.assertEqual([], result.unmatched)

    def test_a_hunk_with_no_name_falls_back_to_the_whole_file(self):
        hunks = {"client:client/phi_shell.cc": [["QuitNow"], []]}
        result = verify_scope.scope(
            verify_scope.load_map(self.dir), ["client:client/phi_shell.cc"],
            hunks)
        self.assertEqual(["one", "three", "two"], result.features)

    def test_a_change_without_a_repository_prefix_is_refused(self):
        with self.assertRaises(ValueError):
            self.scope("client/phi_shell.cc")

    def test_an_empty_map_gives_no_feature_and_keeps_the_changes(self):
        for name in ("one.md", "two.md", "three.md"):
            os.remove(os.path.join(self.dir, name))
        self.write("README.md", EMPTY_README)
        result = self.scope("client:client/phi_shell.cc")
        self.assertEqual([], result.features)
        self.assertEqual(["client:client/phi_shell.cc"], result.unmatched)

    @unittest.skipUnless(HAS_MAP, NO_MAP)
    def test_the_committed_map_has_its_features_and_an_empty_core_set(self):
        loaded = verify_scope.load_map(verify_scope.FEATURES_DIR)
        self.assertEqual(
            ["about-window", "access-start", "address-bar", "agent-capture",
             "agent-channel",
             "agent-control", "agent-cursor", "agent-handoff",
             "agent-keyboard", "agent-layout", "agent-notify",
             "agent-read-article",
             "agent-skill",
             "agent-space-data", "agent-space-edit",
             "agent-user-space",
             "app-menu", "archived-tabs", "auto-archive", "bookmark-tabs",
             "chromium-dialogs",
             "context-menus", "context-menus-overflow", "data-core-mount",
             "data-core-restart",
             "data-core-upgrade",
             "default-browser",
             "desktop-identity",
             "download-toasts",
             "downloads", "downloads-page", "extension-icons",
             "extension-lifecycle",
             "extension-presses", "extensions", "external-open",
             "feedback",
             "first-visit-focus",
             "history-page", "hosted-frame", "incognito-space",
             "incognito-window", "layout-balanced", "layout-default",
             "layout-entries", "logs",
             "multi-window",
             "new-tab-position",
             "omnibox",
             "onboarding", "onboarding-decline",
             "onboarding-scale", "onboarding-scale-small",
             "onboarding-slow-sign-in", "open-source-build", "overlay-dialogs",
             "overlay-host", "overlay-menus", "overlay-store", "page-frame",
             "peek",
             "pinned-icons", "pinned-keep-loaded", "pinned-tab-scope",
             "pinned-tabs", "posthog-oobe", "posthog-upload",
             "profiles", "quit-confirm", "reader-channel",
             "reader-view",
             "restore-discard", "session-restore",
             "settings-advanced",
             "settings-appearance",
             "settings-follow-store", "settings-spaces",
             "settings-spaces-delete",
             "settings-spaces-look", "settings-spaces-new",
             "settings-spaces-profile",
             "settings-spaces-rename",
             "settings-sync-status",
             "settings-window",
             "sidebar-footer", "sidebar-look", "sidebar-toggle", "site-info",
             "space-instances", "space-mismatch", "space-profiles",
             "space-strip", "split-view",
             "sync-join-approval",
             "sync-pairing-choices",
             "sync-remove-device",
             "sync-setup-first-device",
             "sync-start-over",
             "tab-archive-setting",
             "tab-groups",
             "tab-groups-links",
             "tab-groups-overview", "tab-row", "tab-search",
             "token-keyring",
             "url-rules", "window-state"],
            sorted(loaded.depends))
        self.assertEqual([], loaded.core)
        self.assertLessEqual(len(loaded.smoke), 3)

    @unittest.skipUnless(HAS_MAP, NO_MAP)
    def test_the_sign_in_new_tab_hook_files_select_onboarding_not_everything(
            self):
        loaded = verify_scope.load_map(verify_scope.FEATURES_DIR)
        for path in (
                "framework:chrome/browser/ui/navigator/browser_navigator.cc",
                "framework:chrome/browser/ui/navigator/BUILD.gn",
                "framework:chrome/browser/phinomenon/linux_shell/"
                "new_tab_request.cc",
                "framework:chrome/browser/phinomenon/linux_shell/"
                "new_tab_request.h"):
            result = verify_scope.scope(loaded, [path])
            self.assertEqual([], result.unmatched, path)
            self.assertIn("onboarding", result.features, path)
            self.assertLess(len(result.features), len(loaded.depends), path)

    def test_a_core_feature_without_a_file_is_refused(self):
        os.remove(os.path.join(self.dir, "one.md"))
        with self.assertRaises(ValueError):
            verify_scope.load_map(self.dir)


class HunksTest(unittest.TestCase):
    def names(self, diff):
        return verify_scope.parse_hunks(diff)

    def test_a_change_inside_a_function_names_it(self):
        diff = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
                "@@ -10,0 +11,2 @@ void Shell::OnQuit(int a,\n+  x = 1;\n"
                "+  Call(2);\n")
        self.assertEqual({"a.cc": [["OnQuit"]]}, self.names(diff))

    def test_a_definition_on_a_changed_line_is_named_too(self):
        diff = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
                "@@ -10,0 +11,3 @@ void Shell::OnQuit(int a,\n+}\n+\n"
                "+void Shell::NewOne(int b) {\n")
        self.assertEqual({"a.cc": [["OnQuit", "NewOne"]]}, self.names(diff))

    def test_a_class_line_is_no_function_and_statements_are_no_definitions(
            self):
        diff = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
                "@@ -10,0 +11,2 @@ struct Account final : public Gate {\n"
                "+    std::string s(x);\n+    return Foo(1);\n")
        self.assertEqual({"a.cc": [[]]}, self.names(diff))

    def test_a_declaration_in_a_header_is_named(self):
        diff = ("diff --git a/a.h b/a.h\n--- a/a.h\n+++ b/a.h\n"
                "@@ -10,0 +11,2 @@ class Shell final : public Delegate {\n"
                "+  void HoldClose(int a);\n+    int x = Foo(2);\n")
        self.assertEqual({"a.h": [["HoldClose"]]}, self.names(diff))

    def test_dictionary_keys_and_attributes_of_python_are_named(self):
        diff = ("diff --git a/h.py b/h.py\n--- a/h.py\n+++ b/h.py\n"
                "@@ -1,0 +2,2 @@ class Pages:\n+        \"fsg\": \"<b>\",\n"
                "+        self.requests = []\n")
        self.assertEqual({"h.py": [["fsg", "requests"]]}, self.names(diff))

    def test_the_keys_changed_in_a_json_lock_are_named(self):
        diff = ("diff --git a/framework.lock b/framework.lock\n"
                "--- a/framework.lock\n+++ b/framework.lock\n"
                "@@ -1,2 +1,2 @@\n-  \"abi_version\": 10,\n"
                "+  \"abi_version\": 11,\n")
        self.assertEqual({"framework.lock": [["abi_version"]]},
                         self.names(diff))

    def test_a_python_definition_and_a_constant_are_named(self):
        diff = ("diff --git a/h.py b/h.py\n--- a/h.py\n+++ b/h.py\n"
                "@@ -1,0 +2,3 @@ import os\n+LIMIT = 4\n+\n+def beta(x):\n"
                "+    y = foo(x)\n")
        self.assertEqual({"h.py": [["LIMIT", "beta"]]}, self.names(diff))

    def test_types_constants_includes_and_members_are_named(self):
        cc = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
              "@@ -1,0 +2,4 @@\n+#include <x>\n+constexpr int32_t kWidth = 3;\n"
              "+struct PostedKey {\n+  int a;\n")
        self.assertEqual({"a.cc": [["include", "kWidth", "PostedKey"]]},
                         self.names(cc))
        header = ("diff --git a/a.h b/a.h\n--- a/a.h\n+++ b/a.h\n"
                  "@@ -5,0 +6,2 @@ class A {\n+  bool held_ = false;\n"
                  "+  std::vector<int> items_;\n+    WindowFullscreen fullscreen;\n"
                  "+  return x;\n")
        self.assertEqual({"a.h": [["held_", "items_", "fullscreen"]]},
                         self.names(header))

    def test_a_method_defined_inside_a_struct_of_a_source_file_is_named(self):
        diff = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
                "@@ -10,0 +11,2 @@ struct Account final : public Gate {\n"
                "+  void OpenData(int a) override {\n+    Foo(a);\n")
        self.assertEqual({"a.cc": [["OpenData"]]}, self.names(diff))

    def test_file_scope_code_and_constructors_are_not_the_function_before(
            self):
        ctx = "@@ -1,0 +2,1 @@ void Shell::OnShellKey(int k) {\n"
        head = "diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
        for line in ("+int g_scale = Compute();", "+REGISTER_THING(Fullscreen);",
                     "+std::vector<int> g_table = {1, 2};"):
            self.assertIn("file-scope", self.names(head + ctx + line + "\n")
                          ["a.cc"][0], line)
        ctor = self.names(head + ctx + "+Shell::Shell(int x) {\n")["a.cc"][0]
        self.assertIn("Shell", ctor)
        for harmless in ("+}", "+", "+// comment", "+#include <x>"):
            self.assertNotIn("file-scope", self.names(
                head + ctx + harmless + "\n")["a.cc"][0], harmless)

    def test_files_and_hunks_are_kept_apart(self):
        diff = ("diff --git a/a.cc b/a.cc\n--- a/a.cc\n+++ b/a.cc\n"
                "@@ -1 +1 @@ void A::One() {\n-  x\n+  y\n"
                "@@ -9 +9 @@ void A::Two() {\n-  x\n+  y\n"
                "diff --git a/b.cc b/b.cc\n--- a/b.cc\n+++ b/b.cc\n"
                "@@ -1 +1 @@\n-  x\n+  y\n")
        self.assertEqual({"a.cc": [["One"], ["Two"]], "b.cc": [[]]},
                         self.names(diff))


class HelperTest(unittest.TestCase):
    """A helper module of the features narrows by the names it changes."""
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        for name, text in (
                ("README.md", "## Features\n\n## Core set\n"),
                ("one.md", feature()), ("two.md", feature()),
                ("three.md", feature()),
                ("one.py", "import helper\nhelper.alpha()\n"),
                ("two.py", "import helper\nhelper.beta()\nhelper.LIMIT\n"),
                ("three.py", "import helper\nhelper.gamma()\n"),
                ("helper.py", "LIMIT = 3\n\ndef alpha():\n    return inner()"
                 "\n\ndef inner():\n    pass\n\ndef beta():\n    pass\n"
                 "\ndef gamma():\n    pass\n")):
            with open(os.path.join(self.dir, name), "w",
                      encoding="utf-8") as f:
                f.write(text)
        self.path = "client:" + verify_scope.FEATURES_REL + "helper.py"

    def scope(self, names):
        return verify_scope.scope(verify_scope.load_map(self.dir),
                                  [self.path], {self.path: names})

    def test_the_features_that_use_a_changed_function_are_selected(self):
        self.assertEqual(["two"], self.scope([["beta"]]).features)

    def test_a_function_used_by_a_changed_one_counts_too(self):
        # inner() is called by alpha(), which one uses.
        self.assertEqual(["one"], self.scope([["inner"]]).features)

    def test_a_changed_constant_is_found_by_its_name(self):
        self.assertEqual(["two"], self.scope([["LIMIT"]]).features)

    def test_a_hunk_without_a_name_selects_every_feature_that_imports_it(
            self):
        self.assertEqual(["one", "three", "two"], self.scope([[]]).features)

    def test_a_name_nobody_uses_falls_back_to_every_importer(self):
        result = self.scope([["unused"]])
        self.assertEqual(["one", "three", "two"], result.features)

    def test_a_feature_s_own_drive_file_selects_that_feature(self):
        own = "client:" + verify_scope.FEATURES_REL + "two.py"
        result = verify_scope.scope(verify_scope.load_map(self.dir), [own],
                                    {own: [["anything"]]})
        self.assertEqual(["two"], result.features)


class LockRangeTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def git(self, *args):
        subprocess.run(["git", "-C", self.dir, "-c", "user.name=test", "-c",
                        "user.email=test@example.com"] + list(args),
                       check=True, capture_output=True)

    def commit_lock(self, commit):
        with open(os.path.join(self.dir, "framework.lock"), "w",
                  encoding="utf-8") as f:
            f.write('{"commit": "%s", "branch": "b"}\n' % commit)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", commit)

    def test_the_framework_range_a_client_range_moves_the_lock_through(self):
        self.git("init", "-q")
        self.commit_lock("aaa1")
        self.commit_lock("bbb2")
        self.assertEqual("aaa1..bbb2", verify_scope.lock_range(
            self.dir, "HEAD~1..HEAD"))

    def commit_checkout(self, commit):
        path = os.path.join(self.dir, ".claude", "framework-checkout.json")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write('{"commit": "%s", "chromium_src": "/s"}\n' % commit)
        with open(os.path.join(self.dir, "framework.lock"), "w",
                  encoding="utf-8") as f:
            f.write('{"abi_version": 14}\n')
        self.git("add", "-A")
        self.git("commit", "-q", "-m", commit)

    def test_the_range_reads_the_checkout_description_after_the_split(self):
        self.git("init", "-q")
        self.commit_lock("aaa1")
        self.commit_checkout("bbb2")
        self.commit_checkout("ccc3")
        self.assertEqual("aaa1..bbb2", verify_scope.lock_range(
            self.dir, "HEAD~2..HEAD~1"))
        self.assertEqual("bbb2..ccc3", verify_scope.lock_range(
            self.dir, "HEAD~1..HEAD"))
        self.assertEqual("aaa1..ccc3", verify_scope.lock_range(
            self.dir, "HEAD~2"))

    def test_an_unchanged_lock_has_no_range(self):
        self.git("init", "-q")
        self.commit_lock("aaa1")
        self.git("commit", "-q", "--allow-empty", "-m", "other")
        self.assertIsNone(verify_scope.lock_range(self.dir, "HEAD~1..HEAD"))

    def test_a_lock_that_cannot_be_read_has_no_range(self):
        self.git("init", "-q")
        self.git("commit", "-q", "--allow-empty", "-m", "empty")
        self.git("commit", "-q", "--allow-empty", "-m", "empty2")
        self.assertIsNone(verify_scope.lock_range(self.dir, "HEAD~1..HEAD"))


class CommandTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.features = os.path.join(self.dir, "features")
        os.makedirs(self.features)
        for name, text in (("README.md", README),
                           ("one.md", feature("client:a/**")),
                           ("two.md", feature("client:b/**")),
                           ("three.md", feature("framework:c/**"))):
            with open(os.path.join(self.features, name), "w",
                      encoding="utf-8") as f:
                f.write(text)
        self.repo = os.path.join(self.dir, "repo")
        os.makedirs(os.path.join(self.repo, "b"))
        self.git("init", "-q")
        self.git("commit", "-q", "--allow-empty", "-m", "empty")
        with open(os.path.join(self.repo, "b", "x.cc"), "w",
                  encoding="utf-8") as f:
            f.write("x\n")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "change")

    def git(self, *args):
        subprocess.run(["git", "-C", self.repo, "-c", "user.name=test",
                        "-c", "user.email=test@example.com"] + list(args),
                       check=True, capture_output=True)

    def run_script(self, *args):
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "verify_scope.py"),
             "--features", self.features] + list(args),
            capture_output=True, text=True, check=False)

    def test_paths_on_the_command_line(self):
        result = self.run_script("framework:c/d.cc", "client:b/zzz")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(
            "one\tcore\n"
            "three\tframework:c/d.cc\n"
            "two\tsmoke client:b/zzz\n", result.stdout)

    def test_a_file_no_rule_matches_is_said_and_selects_everything(self):
        result = self.run_script("client:zzz")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("# no rule matches, everything selected: client:zzz\n",
                      result.stdout)
        self.assertIn("three\t", result.stdout)

    def test_a_git_range_of_the_client(self):
        result = self.run_script("--client-repo", self.repo,
                                 "--client-range", "HEAD~1..HEAD")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("one\tcore\ntwo\tsmoke client:b/x.cc\n",
                         result.stdout)

    def test_ids_only_for_feeding_the_runner(self):
        result = self.run_script("--ids", "framework:c/d.cc", "client:zzz")
        self.assertEqual("one three two\n", result.stdout)

    def empty_map(self):
        for name in ("one.md", "two.md", "three.md"):
            os.remove(os.path.join(self.features, name))
        with open(os.path.join(self.features, "README.md"), "w",
                  encoding="utf-8") as f:
            f.write(EMPTY_README)

    def test_an_empty_map_says_nothing_to_verify(self):
        self.empty_map()
        result = self.run_script("client:zzz")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(
            "# nothing to verify yet: the feature map has no feature\n"
            "# no rule matches, everything selected: client:zzz\n",
            result.stdout)

    def test_ids_of_an_empty_map_are_an_empty_line(self):
        # So that `verify.py run $(... --ids)` gets no name and answers
        # "nothing to verify yet" itself.
        self.empty_map()
        result = self.run_script("--ids", "client:zzz")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("\n", result.stdout)
        self.assertIn("nothing to verify yet", result.stderr)

    def test_a_bad_range_fails_with_the_git_error(self):
        result = self.run_script("--client-repo", self.repo,
                                 "--client-range", "nope..HEAD")
        self.assertEqual(1, result.returncode)
        self.assertIn("nope", result.stderr)


KEYS_OLD = """
constexpr uint32_t kCtrl = kShellKeyCtrl;
constexpr Entry kTable[] = {
    {kVkT, kCtrl, Command::kNewTab, 0, true},
    {kVkN, kCtrl | kShellKeyShift, Command::kInert, 0, true},
    {kVkO, kCtrl | kShellKeyShift, Command::kInert, 0, false},
    {kVk1 + 1, kCtrl, Command::kSelectSpace, 1, true},
};
"""
# 322876f: Ctrl+Shift+N gets a command (and the enum a member).
KEYS_NEW = KEYS_OLD.replace("kShellKeyShift, Command::kInert, 0, true",
                            "kShellKeyShift, Command::kNewIncognitoWindow, "
                            "0, true")
KEYS_H = """
enum class Command { kNewTab, kInert, kSelectSpace, };
inline constexpr int32_t kVk1 = 0x31;
inline constexpr int32_t kVkN = 0x4E;
inline constexpr int32_t kVkO = 0x4F;
inline constexpr int32_t kVkT = 0x54;
"""
KEYS_H_NEW = KEYS_H.replace("kInert,", "kInert, kNewIncognitoWindow,")
MENU_OLD = r'''
const Row kRows[] = {
    Item(app_menu_id::kNewTab, "New Tab", "Ctrl+T", nullptr,
         Client(Command::kNewTab), Needs::kNothing),
    Sub(app_menu_id::kZoom, "Zoom"),
    Item(app_menu_id::kZoomIn, "Zoom In", "", app_menu_id::kZoom,
         Chromium(kIdcZoomPlus), Needs::kPage),
};
'''
MENU_NEW = MENU_OLD.replace("    Sub(app_menu_id::kZoom",
                            '    Item(app_menu_id::kNew, "New Window", "", '
                            "nullptr, Client(Command::kNewTab), "
                            "Needs::kNothing),\n    Sub(app_menu_id::kZoom")
CC = "client:client/key_commands.cc"
H = "client:client/key_commands.h"
MENU_CC = "client:client/app_menu.cc"

DRIVES = {
    "declares": 'import key_helpers as keys\n'
                'keys.inert("Control_L+Shift_L+n")\n',
    "incog": 'import key_helpers as keys\n'
             'keys.press(s, "new_incognito_window")\n',
    "newtab": 'import key_helpers as keys\nkeys.press(s, "new_tab")\n',
    "quit": 'import key_helpers as keys\nkeys.press(s, "quit")\n',
    "demo": 'import key_helpers as keys\n'
            'keys.not_client("Control_L+Alt_L+Shift_L+" + letter)\n',
    "spacer": 'import key_helpers as keys\nkeys.press_space(s, n)\n',
    "space3": 'import key_helpers as keys\nkeys.press_space(s, 3)\n',
    "space2": 'from key_helpers import press_space as ps\nps(s, 2)\n',
    "passes": 'import key_helpers as keys\nuse(keys)\n',
    "plain": "x = 1\n",
    "table": 'import key_helpers as keys\nfor c in keys.CHORDS: pass\n',
    "chooser": 'import app_menu_helpers as appmenu\n'
               'appmenu.choose(s, shell, "New Tab")\n',
    "zoomer": 'import app_menu_helpers as appmenu\n'
              'appmenu.open_submenu(s, shell, "Zoom")\n',
    "lister": 'import app_menu_helpers as appmenu\n'
              'x = appmenu.ROOT\n',
    "named": 'import app_menu_helpers as appmenu\nNAME, OTHER = "Zoom In", 1'
             '\nappmenu.click_submenu_row(s, t, NAME)\n',
    "opaque": 'import app_menu_helpers as appmenu\n'
              'appmenu.choose(s, shell, row)\n',
    "selector": 'import app_menu_helpers as appmenu\n'
                'appmenu.open_menu(s, appmenu.BUTTON)\nappmenu.SUBMENU\n',
    "undeclared": 'import app_menu_helpers as appmenu\n'
                  'appmenu.open_menu(s, 1)\nappmenu.labels2\n',
    "opener": 'import app_menu_helpers as appmenu\nappmenu.open_menu(s, 1)\n',
    "viahelper": "import helper\n",
}
HELPER = 'import key_helpers as keys\n\ndef f(s):\n    keys.press(s, ' \
         '"new_incognito_window")\n'


def install_modules(directory):
    """The real helper modules (their parsers are what is tested) and empty
    stand-ins for the two they import for the browser."""
    for name in ("key_helpers", "app_menu_helpers"):
        shutil.copy(os.path.join(verify_scope.FEATURES_DIR, name + ".py"),
                    directory)
    for name in ("context_helpers", "r158_handles"):
        with open(os.path.join(directory, name + ".py"), "w") as f:
            f.write("")


@unittest.skipUnless(HAS_MAP, NO_MAP)
class ModuleScopeTest(unittest.TestCase):
    """A changed key or menu row selects the features whose drive files use
    it (B3): the dependence is derived from the helper modules, which say
    which client files they read; the map's own Depends-on lines name none."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.write("README.md", "## Features\n\n## Core set\n")
        install_modules(self.dir)
        self.write("helper.py", HELPER)
        for name, text in DRIVES.items():
            if name != "viahelper":
                self.write(name + ".md", feature("client:never/**"))
            self.write(name + ".py", text)
        self.write("viahelper.md", feature("client:never/**"))
        self.map = verify_scope.load_map(self.dir)

    def write(self, name, text):
        with open(os.path.join(self.dir, name), "w", encoding="utf-8") as f:
            f.write(text)

    def scope(self, changed, ends=None, ranged=None):
        return verify_scope.scope(
            self.map, changed, ends=ends or {},
            ranged=set(changed if ranged is None else ranged))

    def keys(self, old=(KEYS_OLD, KEYS_H), new=(KEYS_NEW, KEYS_H_NEW)):
        return {CC: (old[0], new[0]), H: (old[1], new[1])}

    def selected(self, result):
        return sorted(result.features)

    def test_322876f_selects_what_declares_or_presses_it(self):
        result = self.scope([CC, H], self.keys())
        # "passes" hands the module on: it may name anything.
        self.assertEqual(["declares", "incog", "passes", "table", "viahelper"],
                         self.selected(result))
        self.assertEqual(
            [CC + "[chord:Control_L+Shift_L+n]"],
            [r for r in result.reasons["declares"] if r.startswith(CC)])
        self.assertEqual(
            [CC + "[command:new_incognito_window]"],
            [r for r in result.reasons["incog"] if r.startswith(CC)])

    def test_a_feature_with_its_own_use_of_another_command_is_not_selected(
            self):
        result = self.scope([CC, H], self.keys())
        for name in ("newtab", "quit", "plain", "opener", "demo", "space3"):
            self.assertNotIn(name, result.features)

    def test_a_space_row_selects_its_position_and_a_variable_one(self):
        new = KEYS_OLD.replace("Command::kSelectSpace, 1, true",
                               "Command::kQuit, 0, true")
        result = self.scope([CC], self.keys(new=(new, KEYS_H)))
        self.assertEqual(["passes", "quit", "space2", "spacer", "table"],
                         self.selected(result))
        self.assertNotIn("space3", result.features)

    def test_a_prefix_is_selected_by_a_chord_under_it_only(self):
        other = KEYS_OLD.replace("kVkO, kCtrl | kShellKeyShift, Command::kInert",
                                 "kVkO, kCtrl | kShellKeyShift, Command::kQuit")
        self.assertNotIn("demo", self.scope([CC], self.keys(
            new=(other, KEYS_H))).features)
        under = KEYS_OLD.replace(
            "kVkO, kCtrl | kShellKeyShift",
            "kVkO, kCtrl | kShellKeyShift | kShellKeyAlt")
        self.assertIn("demo", self.scope([CC], self.keys(
            new=(under, KEYS_H))).features)

    def test_a_use_that_is_not_a_call_selects_on_any_change(self):
        self.assertIn("passes", self.scope([CC, H], self.keys()).features)

    def test_a_table_the_module_keeps_may_be_read_for_anything(self):
        self.assertIn("table", self.scope([CC, H], self.keys()).features)

    def test_a_use_in_a_helper_module_counts_for_its_importers(self):
        self.assertIn("viahelper", self.scope([CC, H], self.keys()).features)

    def test_a_change_outside_the_table_selects_every_feature_that_uses_it(
            self):
        result = self.scope([CC], self.keys(new=(KEYS_OLD + "int f();", KEYS_H)))
        self.assertEqual(["declares", "demo", "incog", "newtab", "passes",
                          "quit", "space2", "space3", "spacer", "table",
                          "viahelper"],
                         self.selected(result))
        self.assertNotIn("opener", result.features)
        self.assertNotIn("plain", result.features)
        self.assertNotIn("chooser", result.features)
        self.assertIn(CC + "[any change: not attributed]",
                      result.reasons["quit"])

    def test_a_table_the_parser_cannot_read_selects_every_user(self):
        result = self.scope([CC], self.keys(new=(
            KEYS_NEW.replace("kVkO,", "kVkNope,"), KEYS_H)))
        self.assertIn("quit", result.features)

    def test_a_bare_path_selects_every_user_of_the_module(self):
        result = self.scope([CC], None, ranged=[])
        self.assertIn("quit", result.features)
        self.assertIn("any change: not attributed", " ".join(
            result.reasons["quit"]))

    def test_nothing_that_differs_adds_nothing(self):
        result = self.scope([CC], self.keys(old=(KEYS_OLD, KEYS_H),
                                            new=(KEYS_OLD, KEYS_H)))
        self.assertNotIn("quit", result.features)

    def test_a_row_selects_the_features_that_choose_open_or_list_it(self):
        ends = {MENU_CC: (MENU_OLD, MENU_NEW)}
        result = self.scope([MENU_CC], ends)
        self.assertEqual(["lister", "opaque", "undeclared"],
                         self.selected(result))
        self.assertIn(MENU_CC + "[level:root]", result.reasons["lister"])
        self.assertIn(MENU_CC + "[row:New Window]", result.reasons["opaque"])

    def test_a_row_of_a_submenu_selects_the_ones_that_open_it(self):
        new = MENU_OLD.replace('"Zoom In"', '"Zoom Out"')
        ends = {MENU_CC: (MENU_OLD, new)}
        self.assertEqual(["named", "opaque", "undeclared", "zoomer"],
                         self.selected(self.scope([MENU_CC], ends)))

    def test_a_declared_selector_does_not_select_on_a_row_change(self):
        ends = {MENU_CC: (MENU_OLD, MENU_NEW)}
        result = self.scope([MENU_CC], ends)
        self.assertNotIn("selector", result.features)

    def test_an_undeclared_bare_name_selects_on_a_row_change(self):
        ends = {MENU_CC: (MENU_OLD, MENU_NEW)}
        self.assertIn("undeclared", self.scope([MENU_CC], ends).features)

    def test_a_row_chosen_by_label_selects_its_chooser(self):
        new = MENU_OLD.replace('"New Tab"', '"New Tab 2"')
        ends = {MENU_CC: (MENU_OLD, new)}
        self.assertEqual(["chooser", "lister", "opaque", "undeclared"],
                         self.selected(self.scope([MENU_CC], ends)))

    def test_a_missing_end_selects_every_user(self):
        ends = {MENU_CC: (MENU_OLD, None)}
        result = self.scope([MENU_CC], ends)
        self.assertIn("opener", result.features)
        self.assertNotIn("quit", result.features)

    def test_the_hand_written_lines_still_select(self):
        self.write("quit.md", feature("client:client/key_commands.*"))
        loaded = verify_scope.load_map(self.dir)
        result = verify_scope.scope(loaded, [CC], ends=self.keys(
            old=(KEYS_OLD, KEYS_H), new=(KEYS_OLD, KEYS_H)),
            ranged={CC})
        self.assertEqual(["quit"], [f for f in result.features
                                    if f == "quit"])

    def test_a_module_is_found_by_what_it_declares(self):
        self.assertEqual(
            {"key_helpers": ("key_commands.cc", "key_commands.h"),
             "app_menu_helpers": ("app_menu.cc",)},
            {stem: info.reads for stem, info in self.map.modules.items()})


@unittest.skipUnless(HAS_MAP, NO_MAP)
class ModuleRangeTest(unittest.TestCase):
    """The ends of a range are read with git."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="verify_scope_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.features = os.path.join(self.dir, "features")
        os.makedirs(self.features)
        install_modules(self.features)
        for name in ("press", "other"):
            with open(os.path.join(self.features, name + ".md"), "w",
                      encoding="utf-8") as f:
                f.write(feature("client:never/**"))
        with open(os.path.join(self.features, "README.md"), "w",
                  encoding="utf-8") as f:
            f.write("## Features\n\n## Core set\n")
        for name, key in (("press", "new_incognito_window"),
                          ("other", "quit")):
            with open(os.path.join(self.features, name + ".py"), "w",
                      encoding="utf-8") as f:
                f.write("import key_helpers as keys\n"
                        "keys.press(s, %r)\n" % key)
        self.repo = os.path.join(self.dir, "repo")
        os.makedirs(os.path.join(self.repo, "client"))
        self.git("init", "-q")
        self.commit(KEYS_OLD, KEYS_H)
        self.commit(KEYS_NEW, KEYS_H_NEW)

    def git(self, *args):
        subprocess.run(["git", "-C", self.repo, "-c", "user.name=test",
                        "-c", "user.email=test@example.com"] + list(args),
                       check=True, capture_output=True)

    def commit(self, cc, header):
        for name, text in (("key_commands.cc", cc),
                           ("key_commands.h", header)):
            with open(os.path.join(self.repo, "client", name), "w",
                      encoding="utf-8") as f:
                f.write(text)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "c")

    def run_script(self, *args):
        return subprocess.run(
            [sys.executable, os.path.join(TOOLS_DIR, "verify_scope.py"),
             "--features", self.features, "--client-repo", self.repo] +
            list(args), capture_output=True, text=True, check=False)

    def test_a_range_is_read_at_both_ends(self):
        result = self.run_script("--client-range", "HEAD~1..HEAD")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("press\tclient:client/key_commands.cc"
                      "[command:new_incognito_window]", result.stdout)
        self.assertNotIn("other\t", result.stdout)

    def test_a_bare_path_is_every_user(self):
        result = self.run_script("client:client/key_commands.cc")
        self.assertIn("other\t", result.stdout)
        self.assertIn("press\t", result.stdout)

    def test_a_ref_against_the_working_tree(self):
        with open(os.path.join(self.repo, "client", "key_commands.cc"), "a",
                  encoding="utf-8") as f:
            f.write("int f();\n")
        result = self.run_script("--client-range", "HEAD")
        self.assertIn("other\t", result.stdout)
        self.assertIn("any change: not attributed", result.stdout)


if __name__ == "__main__":
    unittest.main()
