# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""The build number of a package build: a number given when the package is
made. It goes up by one for each numbered package and is not reset with a
new version. build-client.py --stamp-build N compiles it into the library;
make_package.py --build-number N writes it to the package's BUILD file and
refuses a library stamped with another number.

The library carries `PHI-CLIENT-BUILD=<N>` (client/build_marker.cc), so the
number can be read without starting the browser.
"""

import re

DEFINE = "PHI_CLIENT_BUILD_NUMBER"
MARKER_PREFIX = b"PHI-CLIENT-BUILD="
_DIGITS = re.compile(r"^(0|[1-9][0-9]*)$")


def check_number(number):
    """|number| if it is decimal digits only, else exits."""
    if not _DIGITS.match(number):
        raise SystemExit("build_number: %r is not a build number" % number)
    return number


def stamp_number(number):
    """|number| if it can stamp a package library (decimal digits, 1 or
    more; 0 is the development number), else exits saying what to pass."""
    if not _DIGITS.match(number) or number == "0":
        raise SystemExit(
            "build_number: %r is not a build number for a package: pass "
            "the number of this package, a whole number of 1 or more" %
            number)
    return number


def library_build(binary):
    """The number the marker in |binary| names, or None when there is no
    marker, the markers disagree, or the text is not a number."""
    with open(binary, "rb") as f:
        data = f.read()
    found = set()
    start = 0
    while True:
        at = data.find(MARKER_PREFIX, start)
        if at < 0:
            break
        begin = at + len(MARKER_PREFIX)
        end = data.find(b"\0", begin)
        found.add(data[begin:end if end >= 0 else len(data)])
        start = begin
    if len(found) != 1:
        return None
    text = found.pop().decode("ascii", "replace")
    return text if _DIGITS.match(text) else None
