// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/telemetry_launch_events.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "base/values.h"
#include "client/access_controller.h"
#include "client/agent_channel.h"
#include "client/agent_user_space.h"
#include "client/default_browser.h"
#include "client/layout_mode.h"
#include "client/phi_version.h"
#include "client/store/telemetry_uploader.h"
#include "client/telemetry_properties.h"

// LI below: Mac Application/AppControlle+LaunchInfo.swift (dev 3a026ec8).

namespace phi_client {
namespace {

// The whole of `text` as a decimal integer of type T; nothing otherwise.
template <typename T>
std::optional<T> ParseWhole(std::string_view text) {
  T value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (text.empty() || error != std::errc() ||
      end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

// LI:117-121: an int when the build parses as one (Swift Int(String)), else
// the text.
base::Value BuildValue(std::string_view build) {
  if (std::optional<int> number = ParseWhole<int>(build)) {
    return base::Value(*number);
  }
  return base::Value(std::string(build));
}

// LI:509-518, the numbers of kUserAppearanceChoice.
const char* AppearanceName(int choice) {
  switch (choice) {
    case 1:
      return "light";
    case 2:
      return "dark";
    default:
      return "system";
  }
}

}  // namespace

std::optional<LaunchEvent> ConsumeLaunchVersion(GlobalPreferences& preferences,
                                                std::string_view version,
                                                std::string_view build) {
  // An empty text is what an unset key reads as (StringSetting); a build the
  // client writes is never empty (kPhiBuild is "0" unstamped).
  const std::string previous_version =
      preferences.StringSetting(kPosthogVersionKey);
  const std::string previous_build =
      preferences.StringSetting(kPosthogBuildKey);
  LaunchEvent launch;
  if (!previous_build.empty()) {
    if (previous_build == build) {
      return std::nullopt;
    }
    launch.event = "Application Updated";
    if (!previous_version.empty()) {
      launch.properties.Set("previous_version", previous_version);
    }
    launch.properties.Set("previous_build", BuildValue(previous_build));
  } else {
    launch.event = "Application Installed";
  }
  launch.properties.Set("version", std::string(version));
  preferences.SetStringSetting(kPosthogVersionKey, std::string(version));
  launch.properties.Set("build", BuildValue(build));
  preferences.SetStringSetting(kPosthogBuildKey, std::string(build));
  return launch;
}

bool ApplicationOpenedDue(const GlobalPreferences& preferences,
                          int64_t now_ms) {
  const std::optional<int64_t> last = ParseWhole<int64_t>(
      preferences.StringSetting(kApplicationOpenedLastEmission));
  return !last || now_ms - *last >= kApplicationOpenedMinimumIntervalMs;
}

void RecordApplicationOpened(GlobalPreferences& preferences, int64_t now_ms) {
  preferences.SetStringSetting(kApplicationOpenedLastEmission,
                               std::to_string(now_ms));
}

base::DictValue UserDefaultsSnapshotProperties(
    const GlobalPreferences& preferences,
    DefaultBrowserState default_browser) {
  base::DictValue properties;
  // LI:445-448, :453.
  properties.Set("new_tab_behavior", preferences.Setting(kOpenNewTabPageOnCmdT)
                                         ? "ntp"
                                         : "omnibox");
  properties.Set("layout_mode", LayoutModeName(ReadLayoutMode(preferences)));
  properties.Set("appearance",
                 AppearanceName(preferences.IntSetting(kUserAppearanceChoice)));
  // LI:460, as Windows only the flag.
  if (default_browser != DefaultBrowserState::kUnknown) {
    properties.Set("is_phi_default_browser",
                   default_browser == DefaultBrowserState::kDefault);
  }
  // LI:464-469, :474-475, :479.
  properties.Set("peek_view_enabled", preferences.Setting(kPeekViewEnabled));
  properties.Set("always_show_full_url",
                 preferences.Setting(kAlwaysShowUrlPath));
  properties.Set("show_open_tab_indicators",
                 preferences.Setting(kShowOpenTabIndicators));
  properties.Set("dim_unloaded_tab_icons",
                 preferences.Setting(kShowUnloadedTabIndicators));
  properties.Set("restore_last_session_enabled",
                 preferences.Setting(kRestoreLastSession));
  properties.Set("developer_mode_enabled",
                 preferences.Setting(kDeveloperModeEnabled));
  properties.Set("cdp_agent_access_enabled",
                 preferences.Setting(kCDPAgentAccessEnabled));
  properties.Set("auto_tab_groups_enabled",
                 preferences.Setting(kGroupTabsOpenedFromLinks));
  // Mac has no such switch; Windows' key (phi_client_analytics.cc:85).
  properties.Set("agent_user_spaces_enabled",
                 preferences.Setting(kAgentUserSpaceOperationsEnabled));
  return properties;
}

void CaptureLaunchEvents(Telemetry& telemetry,
                         GlobalPreferences& preferences,
                         const LaunchFacts& facts) {
  if (!telemetry.configured()) {
    return;
  }
  // AppController.swift:371 (captureApplicationInstallOrUpdate, LI:343-346).
  if (std::optional<LaunchEvent> version =
          ConsumeLaunchVersion(preferences, kPhiVersion, kPhiBuild)) {
    telemetry.Capture("app", version->event, version->properties);
  }
  // AppController.swift:372 (captureApplicationOpened, LI:357-370).
  RecordApplicationOpened(preferences, facts.now_ms);
  telemetry.Capture("app", "Application Opened",
                    ApplicationOpenedAtLaunchProperties(
                        ReadLayoutMode(preferences), facts.is_guest));
  // AppController.swift:374 (captureUserDefaultsSnapshot, LI:437-497).
  telemetry.Capture(
      "settings", "user_defaults_snapshot",
      UserDefaultsSnapshotProperties(preferences, facts.default_browser));
}

void CaptureApplicationOpenedIfDue(Telemetry& telemetry,
                                   GlobalPreferences& preferences,
                                   bool is_guest,
                                   int64_t now_ms) {
  if (!telemetry.configured() || !ApplicationOpenedDue(preferences, now_ms)) {
    return;
  }
  RecordApplicationOpened(preferences, now_ms);
  telemetry.Capture("app", "Application Opened",
                    ApplicationOpenedAfterLaunchProperties(
                        ReadLayoutMode(preferences), is_guest));
}

}  // namespace phi_client
