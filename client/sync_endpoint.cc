// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/sync_endpoint.h"

#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/auth_session.h"
#include "client/auth_wiring.h"

namespace phi_client {

std::string SyncBaseUrl(const std::vector<std::string>& args) {
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
  (void)args;
  return kProductionSyncBaseUrl;
#else
  constexpr char kSwitch[] = "phi-sync-test-origin";
  const std::optional<std::string> origin = SwitchValue(args, kSwitch);
  if (!origin) {
    return kStagingSyncBaseUrl;
  }
  // The rules of --phi-auth-test-origin: a loopback host and a port, http,
  // nothing else (TestAuthConfig).
  const std::optional<AuthConfig> test = TestAuthConfig(*origin);
  if (!test) {
    std::fprintf(stderr,
                 "[PhiClient] --%s is not a loopback http origin: ignored\n",
                 kSwitch);
    return kStagingSyncBaseUrl;
  }
  const std::optional<std::string> tenant =
      SwitchValue(args, "phi-auth-test-origin");
  if (!tenant || !TestAuthConfig(*tenant)) {
    std::fprintf(stderr,
                 "[PhiClient] --%s is ignored without a test tenant "
                 "(--phi-auth-test-origin)\n",
                 kSwitch);
    return kStagingSyncBaseUrl;
  }
  std::fprintf(stderr, "[PhiClient] sync requests go to the test origin\n");
  return test->scheme + "://" + test->domain;
#endif
}

std::string SyncUrl(std::string_view base, std::string_view path) {
  if (path.empty() || path.front() != '/') {
    return std::string();
  }
  while (!base.empty() && base.back() == '/') {
    base.remove_suffix(1);
  }
  std::string url(base);
  url.append(path);
  return url;
}

}  // namespace phi_client
