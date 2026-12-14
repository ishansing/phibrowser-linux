# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Which framework the client library is built against: the Chromium
version of the framework checkout's chrome/VERSION and the first 12
characters of the commit build-client.py's lock check read. build-client.py compiles both into SOURCE, and only into
it, so a framework that moves recompiles that one file; the feedback report
sends them as metadata.extra's chromium_version and framework_commit.
"""

import os
import re

SOURCE = "client/phi_version.cc"
VERSION_DEFINE = "PHI_CLIENT_CHROMIUM_VERSION"
COMMIT_DEFINE = "PHI_CLIENT_FRAMEWORK_COMMIT"
COMMIT_LENGTH = 12
_PARTS = ("MAJOR", "MINOR", "BUILD", "PATCH")
_NUMBER = re.compile(r"0|[1-9][0-9]*")
_HEAD = re.compile(r"[0-9a-f]{40}")


def chromium_version(src):
    """MAJOR.MINOR.BUILD.PATCH of |src|/chrome/VERSION. Exits with a message
    when the file is missing or a part is missing or not a number."""
    path = os.path.join(src, "chrome", "VERSION")
    try:
        with open(path) as f:
            text = f.read()
    except OSError as error:
        raise SystemExit("framework_version: cannot read chrome/VERSION of "
                         "%s: %s" % (src, error))
    values = dict(line.split("=", 1) for line in text.splitlines()
                  if "=" in line)
    numbers = [values.get(part, "").strip() for part in _PARTS]
    if not all(_NUMBER.fullmatch(number) for number in numbers):
        raise SystemExit("framework_version: %s does not name the four "
                         "numbers %s" % (path, ", ".join(_PARTS)))
    return ".".join(numbers)


def flags(src, head):
    """The compiler flags that define both values as string literals, for
    SOURCE: the Chromium version of the checkout |src| and |head|, the
    framework's full commit hash."""
    return flags_for(chromium_version(src), head)


def flags_for(version, head):
    """flags() of a framework kit, which names |version| (A.B.C.D) and
    |head| itself."""
    parts = version.split(".") if isinstance(version, str) else []
    if len(parts) != 4 or not all(_NUMBER.fullmatch(p) for p in parts):
        raise SystemExit("framework_version: %r is not MAJOR.MINOR.BUILD.PATCH"
                         % (version,))
    if not _HEAD.fullmatch(head):
        raise SystemExit("framework_version: %r is not a full commit hash"
                         % head)
    return ['-D%s="%s"' % (VERSION_DEFINE, version),
            '-D%s="%s"' % (COMMIT_DEFINE, head[:COMMIT_LENGTH])]
