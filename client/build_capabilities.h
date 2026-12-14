// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_BUILD_CAPABILITIES_H_
#define CLIENT_BUILD_CAPABILITIES_H_

namespace phi_client {

// What this build can do, as Mac's PhiBuildCapabilities (phibrowser-mac
// Sources/States/ApplicationState.swift:8-16). An open-source build
// (build-client.py --channel opensource, which defines PHI_OSS_BUILD, Mac's
// name for the same switch) has no sign-in: it always runs as a guest, never
// syncs and reports nothing. Linux has no AI features, so Mac's second
// capability has no counterpart here.
#if defined(PHI_OSS_BUILD)
inline constexpr bool kSupportsAuthentication = false;
#else
inline constexpr bool kSupportsAuthentication = true;
#endif

}  // namespace phi_client

#endif  // CLIENT_BUILD_CAPABILITIES_H_
