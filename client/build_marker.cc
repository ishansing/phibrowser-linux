// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The marker tools/build_number.py reads from a library to know the build
// number it was stamped with (make_package.py refuses a library whose number
// is not the one it writes to the package's BUILD file).

#include "client/phi_version.h"

namespace phi_client {

__attribute__((used, retain)) const char kBuildMarker[] =
    "PHI-CLIENT-BUILD=" PHI_CLIENT_BUILD_STRING;

}  // namespace phi_client
