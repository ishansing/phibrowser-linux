// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What a build channel (client/channel.h) decides: the tenant a build signs in
// against and whether the two test switches exist. The
// same file builds in both channels; each channel runs its own half.

#include "client/channel.h"

#include <optional>
#include <string>
#include <vector>

#include "client/access_state.h"
#include "client/auth_session.h"
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
#include "client/auth_codec.h"
#endif
#include "client/auth_wiring.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

const std::vector<std::string> kBoth = {
    "chrome", "--skip-onboarding",
    "--phi-auth-test-origin=http://127.0.0.1:99"};

#if defined(PHI_CLIENT_RELEASE_CHANNEL)

TEST(ChannelTest, ReleaseMarkerNamesRelease) {
  EXPECT_STREQ("PHI-CLIENT-CHANNEL=release", kChannelMarker);
}

TEST(ChannelTest, ReleaseHasNoStagingService) {
  EXPECT_EQ("https://account.phibrowser.com",
            AccountBaseUrlForDomain("auth.stag.phibrowser.com"));
}

TEST(ChannelTest, ReleaseSignsInAgainstProduction) {
  EXPECT_FALSE(kCanaryChannel);
  EXPECT_EQ(ChannelAuthConfig().domain, ProductionAuthConfig().domain);
  EXPECT_NE(ChannelAuthConfig().domain, "auth.stag.phibrowser.com");
}

TEST(ChannelTest, ReleaseHasNeitherTestSwitch) {
  EXPECT_FALSE(SkipOnboardingRequested(kBoth));
  EXPECT_FALSE(AuthTestConfigFromArgs(kBoth).has_value());
}

#else

#if defined(PHI_OSS_BUILD)
// An open-source build is a Canary build without sign-in; its marker keeps
// the packaging tools from taking it.
TEST(ChannelTest, OpenSourceMarkerNamesOpenSource) {
  EXPECT_STREQ("PHI-CLIENT-CHANNEL=opensource", kChannelMarker);
}
#else
TEST(ChannelTest, CanaryMarkerNamesCanary) {
  EXPECT_STREQ("PHI-CLIENT-CHANNEL=canary", kChannelMarker);
}
#endif

TEST(ChannelTest, CanarySignsInAgainstStaging) {
  EXPECT_TRUE(kCanaryChannel);
  EXPECT_EQ(ChannelAuthConfig().domain, StagingAuthConfig().domain);
  EXPECT_EQ(ChannelAuthConfig().domain, "auth.stag.phibrowser.com");
}

TEST(ChannelTest, CanaryHasBothTestSwitches) {
  EXPECT_TRUE(SkipOnboardingRequested(kBoth));
  const std::optional<AuthConfig> test = AuthTestConfigFromArgs(kBoth);
  ASSERT_TRUE(test.has_value());
  EXPECT_EQ(test.value_or(AuthConfig()).domain, "127.0.0.1:99");
  EXPECT_FALSE(SkipOnboardingRequested({"chrome"}));
  EXPECT_FALSE(AuthTestConfigFromArgs({"chrome"}).has_value());
}

#endif

}  // namespace
}  // namespace phi_client
