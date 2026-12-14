# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Reads the crash dumps a verify run's browsers left, header only.

A minidump holds memory of the process. This module reads exactly: the
exception stream's code (the signal), the "ptype" annotation (the process
type), the "DumpWithoutCrashing-file" and "-line" annotations, and the
time. Nothing else of a dump is decoded, kept, printed or copied (the keys'
names of the others are looked at to skip them, their values never).

The format: Crashpad's minidump extensions (third_party/crashpad/crashpad/
minidump/minidump_extensions.h) on the Windows minidump header. A "dump
without crashing" (base::debug::DumpWithoutCrashing) carries Crashpad's
simulated signal, kSimulatedSigno = -1 (util/posix/signals.h), so its
exception code is 0xffffffff; a real crash has the real signal.

The browser's crash database is <dir>/{new,pending,completed}/*.dmp
(BREAKPAD_DUMP_LOCATION): a dump is written in new/ and moved when done.
"""

import collections
import os
import signal
import struct
import time

SIMULATED = 0xFFFFFFFF
DATABASE_DIRECTORIES = ("new", "pending", "completed")
MAX_DUMP_BYTES = 64 * 1024 * 1024
MAX_ENTRIES = 100000  # Of any table: a corrupt count must not loop for long.

_MDMP = b"MDMP"
_EXCEPTION_STREAM = 6
_CRASHPAD_STREAM = 0x43500001
_ANNOTATIONS = {
    "ptype": "process",
    "DumpWithoutCrashing-file": "file",
    "DumpWithoutCrashing-line": "line",
}

Dump = collections.namedtuple(
    "Dump", "process signal simulated file line time")


class _Bad(Exception):
    pass


def _u32(data, offset):
    if offset < 0 or offset + 4 > len(data):
        raise _Bad()
    return struct.unpack_from("<I", data, offset)[0]


def _pair(data, offset):
    _u32(data, offset + 4)
    return struct.unpack_from("<II", data, offset)


def _string(data, offset):
    length = _u32(data, offset)
    if offset + 4 + length > len(data):
        raise _Bad()
    return data[offset + 4:offset + 4 + length].decode("utf-8", "replace")


def _count(data, offset):
    count = _u32(data, offset)
    if count > MAX_ENTRIES:
        raise _Bad()
    return count


def _wanted(data, key_rva):
    """The field name of the annotation named at |key_rva|, or None."""
    return _ANNOTATIONS.get(_string(data, key_rva))


def _read(data, found):
    if data[:4] != _MDMP:
        raise _Bad()
    streams, directory = _u32(data, 8), _u32(data, 12)
    found["time"] = _u32(data, 20)
    if streams > 1000:
        raise _Bad()
    for i in range(streams):
        kind, _, rva = struct.unpack_from("<III", data, directory + 12 * i)
        if kind == _EXCEPTION_STREAM:
            found["code"] = _u32(data, rva + 8)
        elif kind == _CRASHPAD_STREAM:
            _read_crashpad(data, rva, found)


def _read_crashpad(data, rva, found):
    size, simple = _pair(data, rva + 36)
    if size:
        for j in range(_count(data, simple)):
            key, value = struct.unpack_from("<II", data,
                                            simple + 4 + 8 * j)
            field = _wanted(data, key)
            if field:
                found[field] = _string(data, value)
    size, listing = _pair(data, rva + 44)
    if not size:
        return
    for m in range(_count(data, listing)):
        _, _, info = struct.unpack_from("<III", data, listing + 4 + 12 * m)
        for offset, objects in ((12, False), (20, True)):
            size, table = _pair(data, info + offset)
            if not size:
                continue
            for j in range(_count(data, table)):
                if objects:
                    key, _, _, value = struct.unpack_from(
                        "<IHHI", data, table + 4 + 12 * j)
                else:
                    key, value = struct.unpack_from("<II", data,
                                                    table + 4 + 8 * j)
                field = _wanted(data, key)
                if field:
                    found[field] = _string(data, value)


def read_dump(path):
    """The Dump of the file at |path|; None when it is not a readable
    minidump with an exception stream (truncated, or no dump at all).
    Never raises for the file's content."""
    try:
        if os.path.getsize(path) > MAX_DUMP_BYTES:
            return None
        with open(path, "rb") as f:
            data = f.read()
        found = {}
        _read(data, found)
        if "code" not in found:
            return None
        code = found["code"]
        when = found["time"] or int(os.path.getmtime(path))
        return Dump(found.get("process", "unknown"), code,
                    code == SIMULATED, found.get("file", ""),
                    found.get("line", ""), when)
    except (OSError, _Bad, struct.error):
        return None


def signal_name(number):
    try:
        return "%s (%d)" % (signal.Signals(number).name, number)
    except ValueError:
        return "signal %d" % number


def _paths(crash_dir):
    for sub in DATABASE_DIRECTORIES:
        folder = os.path.join(crash_dir, sub)
        try:
            names = sorted(os.listdir(folder))
        except OSError:
            continue
        for name in names:
            if name.endswith(".dmp"):
                yield sub + "/" + name, os.path.join(folder, name)


def wait_for_writers(crash_dir, timeout=3):
    """Waits until no dump is being written (the handler writes a dump in
    new/ and moves it to pending/ when it is done); False when one still
    is after |timeout| seconds. The handler is a process of its own and
    writes after the crash: this is called before the teardown, which would
    stop it in the middle."""
    deadline = time.monotonic() + timeout
    while True:
        try:
            writing = any(n.endswith(".dmp") for n in os.listdir(
                os.path.join(crash_dir, "new")))
        except OSError:
            writing = False
        if not writing:
            return True
        if time.monotonic() >= deadline:
            return False
        time.sleep(0.05)


def scan(crash_dir, teardown_began):
    """What the dumps of |crash_dir| say about a run whose teardown began
    at |teardown_began| (seconds since the epoch). A real crash before it
    is a failure; a dump without crashing is listed by its file:line; what
    was written after it began (the tool's own doing) is counted apart.
    The Dump's time is the second of its header: the teardown's own second
    counts as after."""
    result = {"dir": crash_dir, "total": 0, "failures": [],
              "without_crashing": [], "after_teardown": 0, "unreadable": []}
    places = collections.Counter()
    for name, path in _paths(crash_dir):
        result["total"] += 1
        dump = read_dump(path)
        if dump is None:
            result["unreadable"].append(name)
        elif dump.time >= int(teardown_began):
            result["after_teardown"] += 1
        elif dump.simulated:
            places["%s:%s" % (dump.file or "?", dump.line or "?")] += 1
        else:
            result["failures"].append(
                "the %s process crashed with %s (dump %s)" % (
                    dump.process, signal_name(dump.signal), name))
    result["without_crashing"] = [
        {"where": where, "count": count}
        for where, count in sorted(places.items())]
    return result
