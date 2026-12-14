#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of the Linux branch of tools/phi-browser-skill/scripts/lib/cdp.mjs:
where it looks for the pointer file and that it starts nothing it was not
told to. Needs node 22 or newer; without it the tests are skipped, saying so.
Run: python3 tools/phi_skill_cdp_test.py"""

import json
import os
import shutil
import subprocess
import tempfile
import time
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
CDP = os.path.join(TOOLS_DIR, "phi-browser-skill", "scripts", "lib", "cdp.mjs")


def node_major():
    node = shutil.which("node")
    if not node:
        return 0
    out = subprocess.run([node, "--version"], capture_output=True, text=True)
    try:
        return int(out.stdout.strip().lstrip("v").split(".")[0])
    except ValueError:
        return 0


SCRIPT = """
import { discoverEndpoints, connectBrowser } from %s
const found = discoverEndpoints().map((e) => e.socketPath)
let message = null
if (process.argv[2] === 'connect') {
  try { await connectBrowser() } catch (e) { message = String(e.message) }
}
console.log(JSON.stringify({ found, message }))
"""


@unittest.skipUnless(node_major() >= 22, "node 22 or newer is needed")
class CdpLinuxTest(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="phi_skill_cdp_test.")
        self.addCleanup(shutil.rmtree, self.root)

    def pointer(self, directory, socket_path):
        os.makedirs(directory, exist_ok=True)
        with open(os.path.join(directory, "CDPAgentSocket"), "w") as f:
            f.write(socket_path + "\n" + "0" * 64 + "\n")

    def run_node(self, env, mode="discover"):
        base = {"PATH": os.environ["PATH"], "HOME": self.root}
        base.update(env)
        script = os.path.join(self.root, "probe.mjs")
        with open(script, "w") as f:
            f.write(SCRIPT % json.dumps(CDP))
        out = subprocess.run(["node", script, mode], env=base,
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(0, out.returncode, out.stderr)
        return json.loads(out.stdout)

    def test_the_override_directory_is_found(self):
        udd = os.path.join(self.root, "udd")
        self.pointer(udd, "/run/x/override.sock")
        result = self.run_node({"PHI_USER_DATA_DIR": udd})
        self.assertEqual(["/run/x/override.sock"], result["found"])

    def test_the_default_directories_are_canary_then_release_in_the_config(
            self):
        cfg = os.path.join(self.root, "cfg")
        self.pointer(os.path.join(cfg, "phi-browser"), "/run/x/release.sock")
        self.pointer(os.path.join(cfg, "phi-browser-canary"),
                     "/run/x/canary.sock")
        result = self.run_node({"XDG_CONFIG_HOME": cfg})
        self.assertEqual(["/run/x/canary.sock", "/run/x/release.sock"],
                         result["found"])

    def test_the_chromium_directory_is_not_looked_at(self):
        self.pointer(os.path.join(self.root, "cfg", "chromium"),
                     "/run/x/chromium.sock")
        result = self.run_node({"XDG_CONFIG_HOME": os.path.join(self.root,
                                                                "cfg")})
        self.assertEqual([], result["found"])

    def test_chrome_config_home_comes_before_xdg(self):
        self.pointer(os.path.join(self.root, "a", "phi-browser-canary"),
                     "/run/a.sock")
        self.pointer(os.path.join(self.root, "b", "phi-browser-canary"),
                     "/run/b.sock")
        result = self.run_node({
            "CHROME_CONFIG_HOME": os.path.join(self.root, "a"),
            "XDG_CONFIG_HOME": os.path.join(self.root, "b")})
        self.assertEqual(["/run/a.sock"], result["found"])

    def test_without_a_config_home_the_default_is_dot_config_in_home(self):
        self.pointer(os.path.join(self.root, ".config", "phi-browser-canary"),
                     "/run/home.sock")
        self.assertEqual(["/run/home.sock"], self.run_node({})["found"])

    def test_the_override_comes_before_the_default(self):
        udd = os.path.join(self.root, "udd")
        self.pointer(udd, "/run/override.sock")
        self.pointer(os.path.join(self.root, ".config", "phi-browser-canary"),
                     "/run/default.sock")
        result = self.run_node({"PHI_USER_DATA_DIR": udd})
        self.assertEqual(["/run/override.sock", "/run/default.sock"],
                         result["found"])

    def test_no_windows_directory_is_looked_at(self):
        local = os.path.join(self.root, "local")
        self.pointer(os.path.join(local, "Phinomenon", "PhiBrowser",
                                  "User Data"), "/run/win1.sock")
        self.pointer(os.path.join(local, "Phi", "User Data"), "/run/win2.sock")
        self.assertEqual([], self.run_node({"LOCALAPPDATA": local})["found"])

    def test_nothing_running_and_no_exe_says_phi_is_not_running(self):
        result = self.run_node({"PHI_USER_DATA_DIR": os.path.join(self.root,
                                                                  "none")},
                               "connect")
        self.assertIn("not running", result["message"])
        self.assertIn("PHI_CLIENT_EXE", result["message"])

    def test_a_windows_install_path_is_not_launched(self):
        # An exe at the Windows default places must not be started.
        marker = os.path.join(self.root, "started")
        local = os.path.join(self.root, "local")
        exe = os.path.join(local, "Phinomenon", "PhiBrowser", "phi_client.exe")
        os.makedirs(os.path.dirname(exe))
        with open(exe, "w") as f:
            f.write("#!/bin/sh\ntouch %s\n" % marker)
        os.chmod(exe, 0o755)
        self.run_node({"LOCALAPPDATA": local, "PROGRAMFILES": local},
                      "connect")
        self.assertFalse(os.path.exists(marker))

    def test_the_override_exe_is_launched_positive_control(self):
        # Without this, the test above would also pass if nothing ever
        # tried to launch anything.
        marker = os.path.join(self.root, "started")
        exe = os.path.join(self.root, "fake-phi")
        with open(exe, "w") as f:
            f.write("#!/bin/sh\ntouch %s\n" % marker)
        os.chmod(exe, 0o755)
        script = os.path.join(self.root, "probe.mjs")
        with open(script, "w") as f:
            f.write(SCRIPT % json.dumps(CDP))
        env = {"PATH": os.environ["PATH"], "HOME": self.root,
               "PHI_CLIENT_EXE": exe,
               "PHI_USER_DATA_DIR": os.path.join(self.root, "none")}
        node = subprocess.Popen(["node", script, "connect"], env=env,
                                stdout=subprocess.DEVNULL)
        try:
            for _ in range(100):
                if os.path.exists(marker):
                    break
                time.sleep(0.1)
        finally:
            node.kill()
            node.wait()
        self.assertTrue(os.path.exists(marker))


if __name__ == "__main__":
    unittest.main()
