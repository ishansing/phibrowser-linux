// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync host per channel and its test switch (Mac
// DataCoreSyncBackend.swift:14-18,39-47 and DataCoreHTTP.swift:20-27). The
// tests are built for the Canary channel.

#include "client/sync_endpoint.h"

#include <cstddef>
#include <string>
#include <vector>

#include "client/auth_wiring.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)

TEST(SyncUrlTest, JoinsTheBaseAndThePathAsMacDoes) {
  // Trailing slashes of the base go; the path is appended as it stands.
  EXPECT_EQ("https://h.test/keys/v1/devices",
            SyncUrl("https://h.test", "/keys/v1/devices"));
  EXPECT_EQ("https://h.test/keys/v1/devices",
            SyncUrl("https://h.test///", "/keys/v1/devices"));
  // A query is kept as it stands, not re-encoded.
  EXPECT_EQ("https://h.test/a?b=c%20d&e=/f",
            SyncUrl("https://h.test/", "/a?b=c%20d&e=/f"));
  // A path that does not start with "/" is no path (Mac url(path:) nil).
  EXPECT_EQ("", SyncUrl("https://h.test", "keys/v1/devices"));
  EXPECT_EQ("", SyncUrl("https://h.test", ""));
}

TEST(SyncBaseUrlTest, TheCanaryChannelUsesTheStagingSyncHost) {
  // The same branch as the store's identity (auth_wiring.cc SyncBackendName).
  ASSERT_EQ(std::string("staging"), SyncBackendName());
  const std::string base = SyncBaseUrl({"phi"});
  EXPECT_EQ(std::string(kStagingSyncBaseUrl), base);
  EXPECT_EQ(0u, base.rfind("https://", 0)) << "not https";
  EXPECT_NE(std::string(kStagingSyncBaseUrl),
            std::string(kProductionSyncBaseUrl));
  EXPECT_EQ(0u, std::string(kProductionSyncBaseUrl).rfind("https://", 0));
}

constexpr char kAuthTest[] = "--phi-auth-test-origin=http://127.0.0.1:5555";

TEST(SyncBaseUrlTest, TheTestOriginNeedsTheTestTenantToo) {
  testing::internal::CaptureStderr();
  EXPECT_EQ("http://127.0.0.1:4321",
            SyncBaseUrl({"phi", kAuthTest,
                         "--phi-sync-test-origin=http://127.0.0.1:4321"}));
  EXPECT_EQ("http://localhost:4321",
            SyncBaseUrl({"phi", "--phi-sync-test-origin=http://localhost:4321",
                         kAuthTest}));
  const std::string said = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos, said.find("sync requests go to the test origin"))
      << said;
  // Without a usable test tenant the real account's token would go to the
  // local server: the channel's host stays.
  testing::internal::CaptureStderr();
  EXPECT_EQ(
      std::string(kStagingSyncBaseUrl),
      SyncBaseUrl({"phi", "--phi-sync-test-origin=http://127.0.0.1:4321"}));
  EXPECT_EQ(std::string(kStagingSyncBaseUrl),
            SyncBaseUrl({"phi", "--phi-auth-test-origin=http://example.com:1",
                         "--phi-sync-test-origin=http://127.0.0.1:4321"}));
  const std::string refused = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos,
            refused.find("sync requests go to the test origin"))
      << refused;
}

TEST(SyncBaseUrlTest, OnlyALoopbackHttpHostAndPortIsTaken) {
  for (const char* value :
       {"http://example.com:80", "https://127.0.0.1:1", "http://127.0.0.1",
        "http://127.0.0.1:1/x", "http://u@127.0.0.1:1", "http://127.0.0.1:x"}) {
    testing::internal::CaptureStderr();
    EXPECT_EQ(std::string(kStagingSyncBaseUrl),
              SyncBaseUrl({"phi", kAuthTest,
                           std::string("--phi-sync-test-origin=") + value}))
        << value;
    const std::string said = testing::internal::GetCapturedStderr();
    // One line, and never the value itself.
    size_t lines = 0;
    for (char c : said) {
      lines += c == '\n' ? 1 : 0;
    }
    EXPECT_EQ(1u, lines) << value << ": " << said;
    EXPECT_NE(std::string::npos, said.find("--phi-sync-test-origin")) << said;
  }
}

TEST(SyncBaseUrlTest, NoSwitchSaysNothing) {
  testing::internal::CaptureStderr();
  SyncBaseUrl({"phi", kAuthTest});
  // The last value wins and a switch after "--" is no switch.
  EXPECT_EQ(std::string(kStagingSyncBaseUrl),
            SyncBaseUrl({"phi", kAuthTest, "--",
                         "--phi-sync-test-origin=http://127.0.0.1:4321"}));
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
}

#endif  // !defined(PHI_CLIENT_RELEASE_CHANNEL)

}  // namespace
}  // namespace phi_client
