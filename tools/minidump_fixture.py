# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Builds tiny minidump-shaped files for the tests of crash_dumps.py.

The bytes are written from the format (the Windows minidump header and
Crashpad's extension streams, third_party/crashpad/crashpad/minidump/
minidump_extensions.h), never copied from a real dump. Only what the
reader looks at is there.
"""

import struct

CRASHPAD_STREAM = 0x43500001
EXCEPTION_STREAM = 6


def _string(blob, text):
    """Appends a length-prefixed UTF-8 string; returns its offset."""
    offset = len(blob)
    data = text.encode("utf-8")
    blob += struct.pack("<I", len(data)) + data
    return offset


def build(code, header_time, top=None, module=None):
    """A dump. |code| is the exception stream's code (None: no such
    stream), |top| and |module| are dicts of annotations: |top| in the
    simple dictionary of the Crashpad stream, |module| in the module
    information's annotation objects (where Chrome's crash keys are)."""
    blob = bytearray(b"\0" * 32)
    streams = []  # (type, offset, size)
    if code is not None:
        offset = len(blob)
        blob += struct.pack("<II", 1, 0) + struct.pack("<I", code) + \
            b"\0" * 156
        streams.append((EXCEPTION_STREAM, offset, 168))

    # The strings first, then the tables that point to them.
    top_entries = [(_string(blob, k), _string(blob, v))
                   for k, v in (top or {}).items()]
    module_entries = [(_string(blob, k), _string(blob, v))
                      for k, v in (module or {}).items()]

    simple_loc = (0, 0)
    if top_entries:
        offset = len(blob)
        blob += struct.pack("<I", len(top_entries))
        for key, value in top_entries:
            blob += struct.pack("<II", key, value)
        simple_loc = (len(blob) - offset, offset)

    module_loc = (0, 0)
    if module_entries:
        objects = len(blob)
        blob += struct.pack("<I", len(module_entries))
        for key, value in module_entries:
            blob += struct.pack("<IHHI", key, 1, 0, value)
        objects_loc = (len(blob) - objects, objects)
        info = len(blob)
        blob += struct.pack("<I", 1) + b"\0" * 8 + struct.pack("<II", 0, 0)
        blob += struct.pack("<II", *objects_loc)
        info_size = len(blob) - info
        listing = len(blob)
        blob += struct.pack("<I", 1) + struct.pack("<III", 0, info_size,
                                                    info)
        module_loc = (len(blob) - listing, listing)

    if top_entries or module_entries:
        offset = len(blob)
        blob += struct.pack("<I", 1) + b"\0" * 32
        blob += struct.pack("<II", *simple_loc)
        blob += struct.pack("<II", *module_loc)
        streams.append((CRASHPAD_STREAM, offset, 52))

    directory = len(blob)
    for kind, offset, size in streams:
        blob += struct.pack("<III", kind, size, offset)
    struct.pack_into("<4sIIIII", blob, 0, b"MDMP", 0xA793, len(streams),
                     directory, 0, header_time)
    return bytes(blob)
