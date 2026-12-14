#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of core_build.py. Run: python3 tools/core_build_test.py

They plan against the real phi-client-core submodule (nothing is compiled
here) and against a directory standing in for a missing one.
"""

import os
import shutil
import sys
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.dirname(TOOLS_DIR)
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)
import core_build  # noqa: E402

CORE = core_build.load_core(REPO_DIR)
OUT = "/out"
SHIM = "/out/framework-include"


def flags_of(job):
    return job[2]


class LoadTest(unittest.TestCase):
    def test_a_missing_core_fails_saying_how_to_check_it_out(self):
        empty = tempfile.mkdtemp(prefix="core_build_test.")
        self.addCleanup(shutil.rmtree, empty)
        with self.assertRaises(SystemExit) as raised:
            core_build.load_core(empty)
        self.assertIn("git submodule update --init phi-client-core",
                      str(raised.exception))


class CoreJobsTest(unittest.TestCase):
    def jobs(self, extra=()):
        return core_build.plan_core(CORE, "clang++", ["--target=t"], SHIM,
                                    OUT, REPO_DIR, extra)

    def test_every_core_and_port_source_gets_one_job(self):
        jobs, objects = self.jobs()
        sources, _ = CORE.core_sources()
        wanted = ([os.path.join(CORE.CLIENT, s) for s in sources]
                  + [os.path.join(CORE.PORT, s) for s in CORE.port_sources()])
        self.assertEqual(sorted(wanted), sorted(job[0] for job in jobs))
        self.assertEqual(sorted(objects), sorted(job[1] for job in jobs))
        self.assertEqual(len(set(objects)), len(objects))

    def test_the_core_keeps_its_own_flags_and_gains_the_protection(self):
        jobs, _ = self.jobs()
        for job in jobs:
            cmd = flags_of(job)
            for flag in (*CORE.CORE_FLAGS, *CORE.WARNINGS, "-fPIC",
                         "-fvisibility=hidden",
                         "-fvisibility-inlines-hidden", "-O2",
                         "--target=t"):
                self.assertIn(flag, cmd, job[0])
            self.assertEqual(["-isystem", SHIM],
                             cmd[cmd.index(SHIM) - 1:cmd.index(SHIM) + 1])

    def test_extra_flags_reach_every_job(self):
        jobs, _ = self.jobs(["-fsanitize=address,undefined"])
        for job in jobs:
            self.assertIn("-fsanitize=address,undefined", flags_of(job))


class VendorJobsTest(unittest.TestCase):
    def test_boringssl_and_sqlite_are_compiled_as_the_core_does_with_pic(self):
        jobs, crypto, sqlite = core_build.plan_vendor(
            CORE, "clang++", ["--target=t"], OUT)
        with open(os.path.join(CORE.BORINGSSL, "sources.txt")) as f:
            names = f.read().split()
        self.assertEqual(len(names), len(crypto))
        by_object = {job[1]: job for job in jobs}
        for flag in (*CORE.BORINGSSL_FLAGS, "-fPIC", "-fvisibility=hidden"):
            self.assertIn(flag, flags_of(by_object[crypto[0]]))
        for flag in (*CORE.SQLITE_DEFINES, "-fPIC", "-fvisibility=hidden",
                     "-x", "c"):
            self.assertIn(flag, flags_of(by_object[sqlite]))
        self.assertNotIn("-std=c++17", flags_of(by_object[sqlite]))
        self.assertEqual(len(names) + 1, len(jobs))

    def test_the_sanitized_sqlite_is_a_different_object(self):
        _, _, plain = core_build.plan_vendor(
            CORE, "clang++", ["--target=t"], OUT)
        jobs, _, san = core_build.plan_vendor(
            CORE, "clang++", ["--target=t"], OUT, sanitize=True)
        self.assertNotEqual(plain, san)
        by_object = {job[1]: job for job in jobs}
        self.assertIn("-fsanitize=address,undefined", flags_of(by_object[san]))


class CoreTestsPlanTest(unittest.TestCase):
    def plan(self):
        out = tempfile.mkdtemp(prefix="core_build_test.")
        self.addCleanup(shutil.rmtree, out)
        return core_build.plan_core_tests(
            CORE, "clang++", ["--target=t"], SHIM, out, REPO_DIR,
            ["crypto-a.o"], "sqlite.o")

    def test_every_listed_test_is_planned_with_asan_ubsan_and_pic(self):
        jobs, links = self.plan()
        names = [name for name, *_ in links]
        self.assertEqual(sorted(t[0] for t in CORE.PORT_TESTS),
                         sorted(names))
        for job in jobs:
            cmd = flags_of(job)
            self.assertIn("-fsanitize=address,undefined", cmd, job[0])
            self.assertIn("-fPIC", cmd, job[0])
            self.assertIn("-fvisibility=hidden", cmd, job[0])
            self.assertIn("-O2", cmd, job[0])
            self.assertNotIn("-O1", cmd, job[0])

    def test_libraries_are_the_vendored_objects(self):
        _, links = self.plan()
        by_name = {name: inputs for name, inputs, *_ in links}
        self.assertIn("sqlite.o", by_name["store_files_test"])
        self.assertNotIn("crypto-a.o", by_name["store_files_test"])
        self.assertIn("crypto-a.o", by_name["base_test"])
        self.assertNotIn("sqlite.o", by_name["base_test"])


if __name__ == "__main__":
    unittest.main()
