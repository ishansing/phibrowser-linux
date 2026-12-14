#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of crash_dumps.py. Run: python3 tools/crash_dumps_test.py

The dumps are made by minidump_fixture.py from the format; no browser.
"""

import os
import shutil
import tempfile
import unittest

import crash_dumps
import minidump_fixture

SIMULATED = 0xFFFFFFFF
SECRET = "memory-of-the-process-0451"


def real_dump(time_=1000, ptype="renderer", code=11):
    return minidump_fixture.build(
        code, time_, top={"secret-key": SECRET},
        module={"ptype": ptype, "another-key": SECRET})


def noise_dump(time_=1000, line="323"):
    return minidump_fixture.build(
        SIMULATED, time_,
        top={"ptype": "browser",
             "DumpWithoutCrashing-file": "content/zygote.cc",
             "DumpWithoutCrashing-line": line, "secret-key": SECRET})


class ReadDumpTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="crash_dumps_test.")
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, data):
        path = os.path.join(self.dir, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def test_a_real_signal_names_its_process_and_signal(self):
        dump = crash_dumps.read_dump(self.write("a.dmp", real_dump()))
        self.assertEqual(("renderer", 11, False, 1000),
                         (dump.process, dump.signal, dump.simulated,
                          dump.time))

    def test_a_simulated_signal_has_its_two_annotations(self):
        dump = crash_dumps.read_dump(self.write("b.dmp", noise_dump()))
        self.assertTrue(dump.simulated)
        self.assertEqual(("content/zygote.cc", "323", "browser"),
                         (dump.file, dump.line, dump.process))

    def test_a_truncated_file_is_unreadable_not_an_error(self):
        for cut in (0, 3, 40, len(real_dump()) - 5):
            path = self.write("c.dmp", real_dump()[:cut])
            self.assertIsNone(crash_dumps.read_dump(path), cut)

    def test_a_file_that_is_no_minidump_is_unreadable(self):
        self.assertIsNone(crash_dumps.read_dump(
            self.write("d.dmp", b"not a dump at all" * 10)))

    def test_nothing_else_of_the_dump_is_read(self):
        for data in (real_dump(), noise_dump()):
            dump = crash_dumps.read_dump(self.write("e.dmp", data))
            self.assertNotIn(SECRET, repr(dump))
            self.assertNotIn("secret-key", repr(dump))


class ScanTest(unittest.TestCase):
    BEGAN = 2000.5  # The teardown began at this time.

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="crash_dumps_test.")
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        os.makedirs(os.path.join(self.dir, "pending"))

    def add(self, name, data):
        with open(os.path.join(self.dir, "pending", name), "wb") as f:
            f.write(data)

    def scan(self):
        return crash_dumps.scan(self.dir, self.BEGAN)

    def test_no_directory_is_no_dump(self):
        shutil.rmtree(self.dir)
        found = self.scan()
        self.assertEqual([], found["failures"])
        self.assertEqual(0, found["total"])

    def test_a_real_crash_before_the_teardown_fails_with_its_line(self):
        self.add("a.dmp", real_dump(time_=1990, ptype="gpu-process"))
        found = self.scan()
        self.assertEqual(1, len(found["failures"]))
        self.assertIn("gpu-process", found["failures"][0])
        self.assertIn("SIGSEGV", found["failures"][0])
        self.assertIn("pending/a.dmp", found["failures"][0])

    def test_a_real_crash_after_the_teardown_began_does_not_fail(self):
        self.add("a.dmp", real_dump(time_=2001))
        found = self.scan()
        self.assertEqual([], found["failures"])
        self.assertEqual(1, found["after_teardown"])

    def test_the_second_the_teardown_began_in_counts_as_after(self):
        self.add("a.dmp", real_dump(time_=2000))
        self.assertEqual([], self.scan()["failures"])

    def test_a_dump_without_crashing_is_listed_and_does_not_fail(self):
        self.add("a.dmp", noise_dump(time_=1990))
        self.add("b.dmp", noise_dump(time_=1991))
        self.add("c.dmp", noise_dump(time_=1991, line="400"))
        found = self.scan()
        self.assertEqual([], found["failures"])
        self.assertEqual(
            [{"where": "content/zygote.cc:323", "count": 2},
             {"where": "content/zygote.cc:400", "count": 1}],
            found["without_crashing"])

    def test_an_unreadable_file_is_counted_and_does_not_fail(self):
        self.add("a.dmp", real_dump()[:30])
        found = self.scan()
        self.assertEqual([], found["failures"])
        self.assertEqual(["pending/a.dmp"], found["unreadable"])

    def test_every_sub_directory_of_the_database_is_read(self):
        for sub in ("new", "completed"):
            os.makedirs(os.path.join(self.dir, sub))
            with open(os.path.join(self.dir, sub, "a.dmp"), "wb") as f:
                f.write(real_dump(time_=1990))
        self.assertEqual(2, len(self.scan()["failures"]))

    def test_the_header_time_is_used_and_the_file_time_when_it_is_zero(self):
        self.add("a.dmp", real_dump(time_=0))
        os.utime(os.path.join(self.dir, "pending", "a.dmp"), (1990, 1990))
        self.assertEqual(1, len(self.scan()["failures"]))


class WaitTest(unittest.TestCase):
    def test_returns_at_once_without_a_dump_being_written(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertTrue(crash_dumps.wait_for_writers(d, timeout=5))

    def test_waits_while_a_dump_is_being_written_and_gives_up(self):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "new"))
            open(os.path.join(d, "new", "x.dmp"), "wb").close()
            self.assertFalse(crash_dumps.wait_for_writers(d, timeout=0.3))


if __name__ == "__main__":
    unittest.main()
