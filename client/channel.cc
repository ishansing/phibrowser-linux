// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The marker tools/library_channel.py reads from a library to know its
// channel (make_package.py refuses a library of another channel than the one
// asked for). The text of the other channel is not in the library.

#include "client/channel.h"

namespace phi_client {

#if defined(PHI_OSS_BUILD)
#define PHI_CHANNEL_MARKER "PHI-CLIENT-CHANNEL=opensource"
#elif defined(PHI_CLIENT_RELEASE_CHANNEL)
#define PHI_CHANNEL_MARKER "PHI-CLIENT-CHANNEL=release"
#else
#define PHI_CHANNEL_MARKER "PHI-CLIENT-CHANNEL=canary"
#endif

__attribute__((used, retain)) const char kChannelMarker[] = PHI_CHANNEL_MARKER;

}  // namespace phi_client
