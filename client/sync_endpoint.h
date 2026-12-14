// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SYNC_ENDPOINT_H_
#define CLIENT_SYNC_ENDPOINT_H_

#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The sync host of each environment (Mac
// Sources/DataCore/DataCoreSyncBackend.swift:14-18). The key service and the
// sync requests share it.
inline constexpr char kProductionSyncBaseUrl[] = "https://sync.phibrowser.com";
#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
// Canary only: a Release library does not contain the staging host, as it
// does not contain the staging tenant (auth_session.h StagingAuthConfig).
inline constexpr char kStagingSyncBaseUrl[] =
    "https://sync.stag.phibrowser.com";
#endif

// The sync host of this channel, on the same branch as SyncBackendName()
// (auth_wiring.h): staging for Canary, production for Release (Mac
// DataCoreSyncBackend.swift:39-47). Canary only:
// `--phi-sync-test-origin=http://HOST:PORT` (a loopback host and a port,
// nothing else, the rules of --phi-auth-test-origin) replaces it, and only
// together with a usable --phi-auth-test-origin, so that a real account's
// token never goes to a local server. A switch that is not taken is said in
// one stderr line and ignored.
std::string SyncBaseUrl(const std::vector<std::string>& args);

// The URL of `path` on the sync host `base`: the trailing slashes of `base`
// removed and `path` appended as it stands, its query included; "" when
// `path` does not start with "/" (Mac DataCoreHTTP.swift:20-27).
std::string SyncUrl(std::string_view base, std::string_view path);

}  // namespace phi_client

#endif  // CLIENT_SYNC_ENDPOINT_H_
