# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""What the tools can read from a client library about its channel.

The library carries the text `PHI-CLIENT-CHANNEL=<channel>` (client/channel.cc)
and a Release library carries none of RELEASE_FORBIDDEN. Used by
build-client.py after a build and by make_package.py before a package.
"""

CHANNELS = ("canary", "release", "opensource")
# What a package may be made of (make_package.py --channel): an open-source
# library is for a build from source, with no sign-in, never a package.
PACKAGE_CHANNELS = ("canary", "release")
MARKER_PREFIX = b"PHI-CLIENT-CHANNEL="

# What a Release library must not carry: the test switches and
# the staging tenant. The compiler may split a long string into 8 or 16 byte
# pieces, so each entry is a piece of 8 bytes or less, taken at an offset of a
# multiple of 8 and not shared with a production string.
RELEASE_FORBIDDEN = (
    b"skip-onb",     # --skip-onboarding
    b"phi-auth",     # --phi-auth-test-origin (first 8 bytes)
    b"auth.sta",     # auth.stag.phibrowser.com
    b"er-stag.",     # phibrowser-stag.us.auth0.com
    b"360ZYEcp",     # the staging client id
    b"stag.phi",     # account.stag.phibrowser.com
)


def forbidden_strings(binary, forbidden=RELEASE_FORBIDDEN):
    """The entries of |forbidden| (bytes) found in the file |binary|."""
    with open(binary, "rb") as f:
        data = f.read()
    return [name.decode() for name in forbidden if name in data]


def library_channel(binary):
    """The channel the marker in |binary| names, or None when there is no
    marker, the markers disagree, or the name is not a channel."""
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
    name = found.pop().decode("ascii", "replace")
    return name if name in CHANNELS else None
