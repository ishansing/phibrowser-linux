// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The launch's analytics events: the version record (Mac
// AppControlle+LaunchInfo.swift:88-121, LI below), the hourly throttle of
// Application Opened (LI:19-55) and the settings snapshot (LI:437-497, limited
// to Linux's settings). The order of the events in one start is the delegate's
// (its test).

#include "client/telemetry_launch_events.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>

#include "base/values.h"
#include "client/access_controller.h"
#include "client/agent_channel.h"
#include "client/agent_user_space.h"
#include "client/default_browser.h"
#include "client/layout_mode.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::set<std::string> Keys(const base::DictValue& dict) {
  std::set<std::string> keys;
  for (const auto [key, value] : dict) {
    keys.insert(key);
  }
  return keys;
}

// Test 1, LI:102-114: nothing recorded -> Installed with the version and
// the build as an int; both recorded.
TEST(TelemetryLaunchEventsTest, NoRecordIsAnInstall) {
  FakePreferences preferences;
  const LaunchEvent event =
      ConsumeLaunchVersion(preferences, "0.1.3", "42").value_or(LaunchEvent());
  EXPECT_EQ(event.event, "Application Installed");
  EXPECT_EQ(Keys(event.properties),
            std::set<std::string>({"version", "build"}));
  EXPECT_EQ(*event.properties.FindString("version"), "0.1.3");
  EXPECT_EQ(event.properties.FindInt("build"), 42);
  EXPECT_EQ(preferences.strings["PHGVersionKey"], "0.1.3");
  EXPECT_EQ(preferences.strings["PHGBuildKeyV2"], "42");
}

// LI:94-96: the same build -> nothing, and nothing written.
TEST(TelemetryLaunchEventsTest, TheSameBuildIsNothing) {
  FakePreferences preferences;
  preferences.strings["PHGVersionKey"] = "0.1.2";
  preferences.strings["PHGBuildKeyV2"] = "42";
  EXPECT_FALSE(ConsumeLaunchVersion(preferences, "0.1.3", "42"));
  EXPECT_TRUE(preferences.log.empty());
}

// LI:97-101: another build -> Updated with the previous ones.
TEST(TelemetryLaunchEventsTest, AnotherBuildIsAnUpdate) {
  FakePreferences preferences;
  preferences.strings["PHGVersionKey"] = "0.1.2";
  preferences.strings["PHGBuildKeyV2"] = "41";
  const LaunchEvent event =
      ConsumeLaunchVersion(preferences, "0.1.3", "42").value_or(LaunchEvent());
  EXPECT_EQ(event.event, "Application Updated");
  EXPECT_EQ(Keys(event.properties),
            std::set<std::string>(
                {"version", "build", "previous_version", "previous_build"}));
  EXPECT_EQ(*event.properties.FindString("version"), "0.1.3");
  EXPECT_EQ(event.properties.FindInt("build"), 42);
  EXPECT_EQ(*event.properties.FindString("previous_version"), "0.1.2");
  EXPECT_EQ(event.properties.FindInt("previous_build"), 41);
  EXPECT_EQ(preferences.strings["PHGVersionKey"], "0.1.3");
  EXPECT_EQ(preferences.strings["PHGBuildKeyV2"], "42");
}

// LI:98-100: no recorded version -> no previous_version.
TEST(TelemetryLaunchEventsTest, AnUpdateWithoutARecordedVersion) {
  FakePreferences preferences;
  preferences.strings["PHGBuildKeyV2"] = "41";
  const LaunchEvent event =
      ConsumeLaunchVersion(preferences, "0.1.3", "42").value_or(LaunchEvent());
  EXPECT_EQ(event.event, "Application Updated");
  EXPECT_EQ(Keys(event.properties),
            std::set<std::string>({"version", "build", "previous_build"}));
}

// LI:117-121: a build that is no integer is sent as the text.
TEST(TelemetryLaunchEventsTest, ABuildThatIsNoNumberIsText) {
  FakePreferences preferences;
  preferences.strings["PHGBuildKeyV2"] = "abc";
  const LaunchEvent event =
      ConsumeLaunchVersion(preferences, "0.1.3", "x1").value_or(LaunchEvent());
  EXPECT_EQ(*event.properties.FindString("build"), "x1");
  EXPECT_EQ(*event.properties.FindString("previous_build"), "abc");
}

constexpr int64_t kT = 1'765'000'000'000;  // Some unix time in ms.
constexpr int64_t kSecond = 1000;

// Test 3, LI:43-46: never sent -> due.
TEST(TelemetryLaunchEventsTest, NeverSentIsDue) {
  FakePreferences preferences;
  EXPECT_TRUE(ApplicationOpenedDue(preferences, kT));
}

// LI:43-46, LI:52-54: due again only 3600 s after the recorded time.
TEST(TelemetryLaunchEventsTest, TheThrottleWaitsAnHour) {
  FakePreferences preferences;
  RecordApplicationOpened(preferences, kT);
  EXPECT_EQ(preferences.strings["posthogApplicationOpenedLastEmission"],
            "1765000000000");
  EXPECT_FALSE(ApplicationOpenedDue(preferences, kT));
  EXPECT_FALSE(ApplicationOpenedDue(preferences, kT + 10 * kSecond));
  EXPECT_FALSE(ApplicationOpenedDue(preferences, kT + 3599 * kSecond));
  EXPECT_TRUE(ApplicationOpenedDue(preferences, kT + 3600 * kSecond));
}

// A stored time in the future (the clock was set back): Mac's comparison as
// written, now - last >= 3600 s, so nothing until an hour after it.
TEST(TelemetryLaunchEventsTest, ATimeInTheFutureHoldsUntilAnHourAfterIt) {
  FakePreferences preferences;
  RecordApplicationOpened(preferences, kT + 7200 * kSecond);
  EXPECT_FALSE(ApplicationOpenedDue(preferences, kT));
  EXPECT_FALSE(ApplicationOpenedDue(preferences, kT + 10799 * kSecond));
  EXPECT_TRUE(ApplicationOpenedDue(preferences, kT + 10800 * kSecond));
}

// A Linux choice: text that does not parse counts as
// never sent.
TEST(TelemetryLaunchEventsTest, AStoredTimeThatIsNoNumberIsNeverSent) {
  FakePreferences preferences;
  preferences.strings["posthogApplicationOpenedLastEmission"] = "yesterday";
  EXPECT_TRUE(ApplicationOpenedDue(preferences, kT));
  preferences.strings["posthogApplicationOpenedLastEmission"] = "12x";
  EXPECT_TRUE(ApplicationOpenedDue(preferences, kT));
}

const std::set<std::string> kSnapshotKeys = {
    "new_tab_behavior",
    "layout_mode",
    "appearance",
    "peek_view_enabled",
    "always_show_full_url",
    "show_open_tab_indicators",
    "dim_unloaded_tab_icons",
    "restore_last_session_enabled",
    "developer_mode_enabled",
    "cdp_agent_access_enabled",
    "auto_tab_groups_enabled",
    "agent_user_spaces_enabled",
};

// Test 4: the defaults (access_controller.h, agent_channel.h,
// agent_user_space.h; Mac's defaults), and exactly the "yes" keys
// Linux settles on while the default browser is not read.
TEST(TelemetryLaunchEventsTest, TheSnapshotOfTheDefaults) {
  FakePreferences preferences;
  const base::DictValue snapshot = UserDefaultsSnapshotProperties(
      preferences, DefaultBrowserState::kUnknown);
  EXPECT_EQ(Keys(snapshot), kSnapshotKeys);
  EXPECT_EQ(*snapshot.FindString("new_tab_behavior"), "ntp");
  EXPECT_EQ(*snapshot.FindString("layout_mode"), "balanced");
  EXPECT_EQ(*snapshot.FindString("appearance"), "system");
  EXPECT_EQ(snapshot.FindBool("peek_view_enabled"), true);
  EXPECT_EQ(snapshot.FindBool("always_show_full_url"), false);
  EXPECT_EQ(snapshot.FindBool("show_open_tab_indicators"), false);
  EXPECT_EQ(snapshot.FindBool("dim_unloaded_tab_icons"), true);
  EXPECT_EQ(snapshot.FindBool("restore_last_session_enabled"), true);
  EXPECT_EQ(snapshot.FindBool("developer_mode_enabled"), false);
  EXPECT_EQ(snapshot.FindBool("cdp_agent_access_enabled"), false);
  EXPECT_EQ(snapshot.FindBool("auto_tab_groups_enabled"), false);
  EXPECT_EQ(snapshot.FindBool("agent_user_spaces_enabled"), false);
}

// Every value read from its own setting: each set to what its default is
// not.
TEST(TelemetryLaunchEventsTest, TheSnapshotReadsEverySetting) {
  FakePreferences preferences;
  preferences.SetSetting(kOpenNewTabPageOnCmdT, false);
  StoreLayoutMode(preferences, LayoutMode::kPerformance);
  preferences.SetIntSetting(kUserAppearanceChoice, 2);
  preferences.SetSetting(kPeekViewEnabled, false);
  preferences.SetSetting(kAlwaysShowUrlPath, true);
  preferences.SetSetting(kShowOpenTabIndicators, true);
  preferences.SetSetting(kShowUnloadedTabIndicators, false);
  preferences.SetSetting(kRestoreLastSession, false);
  preferences.SetSetting(kDeveloperModeEnabled, true);
  preferences.SetSetting(kCDPAgentAccessEnabled, true);
  preferences.SetSetting(kGroupTabsOpenedFromLinks, true);
  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  const base::DictValue snapshot = UserDefaultsSnapshotProperties(
      preferences, DefaultBrowserState::kUnknown);
  EXPECT_EQ(Keys(snapshot), kSnapshotKeys);
  EXPECT_EQ(*snapshot.FindString("new_tab_behavior"), "omnibox");
  EXPECT_EQ(*snapshot.FindString("layout_mode"), "performance");
  EXPECT_EQ(*snapshot.FindString("appearance"), "dark");
  EXPECT_EQ(snapshot.FindBool("peek_view_enabled"), false);
  EXPECT_EQ(snapshot.FindBool("always_show_full_url"), true);
  EXPECT_EQ(snapshot.FindBool("show_open_tab_indicators"), true);
  EXPECT_EQ(snapshot.FindBool("dim_unloaded_tab_icons"), false);
  EXPECT_EQ(snapshot.FindBool("restore_last_session_enabled"), false);
  EXPECT_EQ(snapshot.FindBool("developer_mode_enabled"), true);
  EXPECT_EQ(snapshot.FindBool("cdp_agent_access_enabled"), true);
  EXPECT_EQ(snapshot.FindBool("auto_tab_groups_enabled"), true);
  EXPECT_EQ(snapshot.FindBool("agent_user_spaces_enabled"), true);

  preferences.SetIntSetting(kUserAppearanceChoice, 1);
  EXPECT_EQ(*UserDefaultsSnapshotProperties(preferences,
                                            DefaultBrowserState::kUnknown)
                 .FindString("appearance"),
            "light");
}

// is_phi_default_browser only once the read answered; the
// name and the id of the default browser never.
TEST(TelemetryLaunchEventsTest, TheDefaultBrowserOnlyWhenRead) {
  FakePreferences preferences;
  const base::DictValue is_default = UserDefaultsSnapshotProperties(
      preferences, DefaultBrowserState::kDefault);
  EXPECT_EQ(is_default.FindBool("is_phi_default_browser"), true);
  EXPECT_EQ(is_default.size(), kSnapshotKeys.size() + 1);
  EXPECT_FALSE(is_default.contains("default_browser_name"));
  EXPECT_FALSE(is_default.contains("default_browser_bundle_id"));
  EXPECT_EQ(UserDefaultsSnapshotProperties(preferences,
                                           DefaultBrowserState::kNotDefault)
                .FindBool("is_phi_default_browser"),
            false);
  EXPECT_EQ(UserDefaultsSnapshotProperties(preferences,
                                           DefaultBrowserState::kCannotSet)
                .FindBool("is_phi_default_browser"),
            false);
}

}  // namespace
}  // namespace phi_client
