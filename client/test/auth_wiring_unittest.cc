// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pieces of the sign-in's wiring that decide something: which tenant the
// session talks to (the product's, unless a test points it at a loopback
// server), and what holds the refresh token.

#include "client/auth_wiring.h"
#include "client/auth_session.h"
#include "client/curl_http_client.h"
#include "client/secret_store.h"

#include <unistd.h>

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

#if !defined(PHI_CLIENT_RELEASE_CHANNEL)
TEST(TestAuthConfigTest, ALoopbackHttpOriginWithAPortIsTheTestTenant) {
  const std::optional<AuthConfig> config =
      TestAuthConfig("http://127.0.0.1:43111");
  const std::optional<AuthConfig> local = TestAuthConfig("http://localhost:80");
  const std::optional<AuthConfig> v6 = TestAuthConfig("http://[::1]:8080");
  if (!config.has_value() || !local.has_value() || !v6.has_value()) {
    FAIL();
  }
  EXPECT_EQ(config->domain, "127.0.0.1:43111");
  EXPECT_EQ(config->scheme, "http");
  EXPECT_EQ(local->domain, "localhost:80");
  EXPECT_EQ(v6->domain, "[::1]:8080");
}

TEST(TestAuthConfigTest, NothingElseIsATestTenant) {
  for (const char* value :
       {"", "127.0.0.1:1", "https://127.0.0.1:1", "http://example.com:80",
        "http://127.0.0.1", "http://127.0.0.1:", "http://:80",
        "http://127.0.0.1:80/", "http://127.0.0.1:80/x",
        "http://u:p@127.0.0.1:80", "http://127.0.0.1:80?x",
        "http://127.0.0.1:8a", "http://127.0.0.1:123456",
        "http://127.0.0.1.evil.test:80", "http://evil.test:80#127.0.0.1:1",
        "ftp://127.0.0.1:21"}) {
    EXPECT_FALSE(TestAuthConfig(value).has_value()) << value;
  }
}
#endif

// The product's HTTP client tells the client's log what went
// wrong (the port's own texts: never a URL, a header or a body).
TEST(ProductHttpOptionsTest, TheDiagnosticsReachTheClientsLog) {
  const CurlHttpOptions options = ProductHttpOptions();
  ASSERT_TRUE(static_cast<bool>(options.log));
  testing::internal::CaptureStderr();
  options.log("http: a request was refused before it was sent");
  const std::string out = testing::internal::GetCapturedStderr();
  EXPECT_EQ("[PhiClient] http: a request was refused before it was sent\n",
            out);
}

TEST(SwitchValueTest, TheLastValueWinsAndOnlyBeforeTheDashes) {
  const std::vector<std::string> args = {"chrome", "--a=1", "--a=2", "--",
                                         "--a=3"};
  EXPECT_EQ(SwitchValue(args, "a"), "2");
  EXPECT_EQ(SwitchValue(args, "b"), std::nullopt);
}

TEST(SwitchValueTest, AnArgumentThatOnlyContainsTheSwitchIsNotOne) {
  const std::vector<std::string> args = {"chrome", "http://x/ --a=1", "--aa=1",
                                         "a=1"};
  EXPECT_EQ(SwitchValue(args, "a"), std::nullopt);
}

TEST(SwitchValueTest, TheProgramNameIsNotASwitch) {
  EXPECT_EQ(SwitchValue({"--a=1"}, "a"), std::nullopt);
}

// The keyring item is told apart by the user data directory, by a hash
// of its path (fixed length, and the path is not shown to every keyring
// client). The literal is sha256 of the path text, first 16 bytes in hex.
TEST(UserDataScopeTest, IsAHashOfThePathWithoutATrailingSlash) {
  EXPECT_EQ(UserDataScope("/home/u/.config/phi"),
            "f1bcbe311d9ad5652af7aebd3dedd58d");
  EXPECT_EQ(UserDataScope("/home/u/.config/phi/"),
            UserDataScope("/home/u/.config/phi"));
  EXPECT_NE(UserDataScope("/home/u/.config/phi2"),
            UserDataScope("/home/u/.config/phi"));
}

TEST(TokenStoreWiringTest, FydeOsSavesInAFileEverywhereElseNothingIsSaved) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() /
      ("phi_wiring_test_" + std::to_string(::getpid()));
  std::filesystem::create_directories(dir);
  TokenStoreWiring fyde = ChooseTokenStoreForUiThread(
      "CHROMEOS_RELEASE_NAME=Chromium OS\n", dir.string());
  EXPECT_EQ(fyde.storage, TokenStorage::kCryptohome);
  EXPECT_NE(fyde.store, nullptr);
  TokenStoreWiring desktop =
      ChooseTokenStoreForUiThread("DISTRIB_ID=Ubuntu\n", dir.string());
  EXPECT_EQ(desktop.storage, TokenStorage::kNone);
  EXPECT_EQ(desktop.store, nullptr);
  TokenStoreWiring empty = ChooseTokenStoreForUiThread("", dir.string());
  EXPECT_EQ(empty.storage, TokenStorage::kNone);
  std::error_code ignored;
  std::filesystem::remove_all(dir, ignored);
}

}  // namespace
}  // namespace phi_client
