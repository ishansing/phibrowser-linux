// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The analytics properties the library computes itself: the sender
// properties every event carries and the launch's Application Opened (Mac
// AppControlle+LaunchInfo.swift: 357-370 and the beforeSend enrichment,
// AppController.swift:344-347).

#include "client/telemetry_properties.h"

#include <set>
#include <string>

#include "base/values.h"
#include "client/layout_mode.h"
#include "client/phi_version.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The unit tests are built as Canary unless --channel release says so.
#if defined(PHI_CLIENT_RELEASE_CHANNEL)
constexpr char kTestBuildNamespace[] = "com.phibrowser.linux";
#else
constexpr char kTestBuildNamespace[] = "com.phibrowser.canary.linux";
#endif

std::set<std::string> Keys(const base::DictValue& dict) {
  std::set<std::string> keys;
  for (const auto [key, value] : dict) {
    keys.insert(key);
  }
  return keys;
}

TEST(TelemetryPropertiesTest, SenderProperties) {
  const base::DictValue sender = TelemetrySenderProperties();
  EXPECT_EQ(Keys(sender),
            std::set<std::string>({"$lib", "$lib_version", "$app_version",
                                   "$app_build", "$app_namespace", "$os",
                                   "$os_version", "$device_type"}));
  EXPECT_EQ(*sender.FindString("$lib"), "phibrowser-linux");
  EXPECT_EQ(*sender.FindString("$lib_version"), kPhiVersion);
  EXPECT_EQ(*sender.FindString("$app_version"), kPhiVersion);
  // The unit tests are built without a build number.
  EXPECT_EQ(*sender.FindString("$app_build"), "0");
  EXPECT_EQ(*sender.FindString("$app_namespace"), kTestBuildNamespace);
  EXPECT_EQ(*sender.FindString("$os"), "Linux");
  EXPECT_FALSE(sender.FindString("$os_version")->empty());
  EXPECT_EQ(*sender.FindString("$device_type"), "Desktop");
}

TEST(TelemetryPropertiesTest, NamespaceByChannel) {
  EXPECT_EQ(TelemetryAppNamespace(true), "com.phibrowser.canary.linux");
  EXPECT_EQ(TelemetryAppNamespace(false), "com.phibrowser.linux");
}

TEST(TelemetryPropertiesTest, ApplicationOpenedAtLaunch) {
  const base::DictValue opened =
      ApplicationOpenedAtLaunchProperties(LayoutMode::kPerformance, true);
  EXPECT_EQ(Keys(opened), std::set<std::string>(
                              {"from_background", "version", "build",
                               "layout_mode", "ai_enabled", "is_guest_mode"}));
  EXPECT_EQ(opened.FindBool("from_background"), false);
  EXPECT_EQ(*opened.FindString("version"), kPhiVersion);
  // A string, as Mac's CFBundleVersion.
  EXPECT_EQ(*opened.FindString("build"), "0");
  EXPECT_EQ(*opened.FindString("layout_mode"), "performance");
  EXPECT_EQ(opened.FindBool("ai_enabled"), false);
  EXPECT_EQ(opened.FindBool("is_guest_mode"), true);

  const base::DictValue balanced =
      ApplicationOpenedAtLaunchProperties(LayoutMode::kBalanced, false);
  EXPECT_EQ(*balanced.FindString("layout_mode"), "balanced");
  EXPECT_EQ(balanced.FindBool("is_guest_mode"), false);
}

// Application Opened on an activation (Mac
// captureApplicationOpened(fromBackground: true),
// AppControlle+LaunchInfo.swift:357-370): no version and no build, the same
// enrichment (AppController.swift:344-347).
TEST(TelemetryPropertiesTest, ApplicationOpenedAfterLaunch) {
  const base::DictValue opened =
      ApplicationOpenedAfterLaunchProperties(LayoutMode::kPerformance, true);
  EXPECT_EQ(Keys(opened),
            std::set<std::string>({"from_background", "layout_mode",
                                   "ai_enabled", "is_guest_mode"}));
  EXPECT_EQ(opened.FindBool("from_background"), true);
  EXPECT_EQ(*opened.FindString("layout_mode"), "performance");
  EXPECT_EQ(opened.FindBool("ai_enabled"), false);
  EXPECT_EQ(opened.FindBool("is_guest_mode"), true);
  EXPECT_EQ(ApplicationOpenedAfterLaunchProperties(LayoutMode::kBalanced, false)
                .FindBool("is_guest_mode"),
            false);
}

}  // namespace
}  // namespace phi_client
