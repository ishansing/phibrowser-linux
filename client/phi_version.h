// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PHI_VERSION_H_
#define CLIENT_PHI_VERSION_H_

namespace phi_client {

// What the About window shows as Phi's own version (provisional): the
// one place the client names it, as the
// Windows client's phi_version.h does (PHI_WIN_VERSION_STRING and
// PHI_WIN_VERSION_BUILD). The build number is stamped when a package is
// made; until then 0: build-client.py --stamp-build defines
// PHI_CLIENT_BUILD_NUMBER (the number given for that package,
// tools/build_number.py) for that library only, and this file is not edited.
// Mac reads the same two values from the bundle's CFBundleShortVersionString
// and CFBundleVersion (AboutView.swift:13-17) and shows them as "Version %@
// (%@)" (:99-103).
inline constexpr char kPhiAppName[] = "Phi";
inline constexpr char kPhiVersion[] = "0.1.6";
#if defined(PHI_CLIENT_BUILD_NUMBER)
#define PHI_CLIENT_STRINGIFY_(x) #x
#define PHI_CLIENT_STRINGIFY(x) PHI_CLIENT_STRINGIFY_(x)
#define PHI_CLIENT_BUILD_STRING PHI_CLIENT_STRINGIFY(PHI_CLIENT_BUILD_NUMBER)
#else
#define PHI_CLIENT_BUILD_STRING "0"
#endif
inline constexpr char kPhiBuild[] = PHI_CLIENT_BUILD_STRING;

// The framework the library was built against, for the feedback
// report's metadata.extra: the Chromium version of its chrome/VERSION
// ("158.0.8127.106") and the first 12 characters of its commit. build-client.py
// compiles them into phi_version.cc alone (tools/framework_version.py), so a
// framework that moves recompiles that one file; "" in a build made without
// them.
const char* FrameworkChromiumVersion();
const char* FrameworkCommit();

}  // namespace phi_client

#endif  // CLIENT_PHI_VERSION_H_
