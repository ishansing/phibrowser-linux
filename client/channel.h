// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CHANNEL_H_
#define CLIENT_CHANNEL_H_

// The build channel, as Mac's Canary and Release configurations
// (phibrowser-mac Configs/Release-Canary.xcconfig defines NIGHTLY_BUILD;
// AuthManager.swift:693-700, :816-823 pick the tenant by it). The default is
// Canary: the staging tenant and the test switches --skip-onboarding and
// --phi-auth-test-origin. A Release build (build-client.py --channel release,
// which defines PHI_CLIENT_RELEASE_CHANNEL) signs in against production and
// has neither switch: their text is not in the library. An open-source build
// (--channel opensource, which defines PHI_OSS_BUILD) is otherwise a Canary
// build, as Mac's OpenSource configuration sets NIGHTLY_BUILD
// (Phi.xcodeproj/project.pbxproj:5670, 5677), without sign-in
// (client/build_capabilities.h): it has no account, so the tenant and the
// test switches reach nothing.

namespace phi_client {

// "PHI-CLIENT-CHANNEL=canary", "=release" or "=opensource": what the tools read
// from the library (tools/library_channel.py).
extern const char kChannelMarker[];

#if defined(PHI_CLIENT_RELEASE_CHANNEL)
inline constexpr bool kCanaryChannel = false;
#else
inline constexpr bool kCanaryChannel = true;
#endif

}  // namespace phi_client

#endif  // CLIENT_CHANNEL_H_
