// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TELEMETRY_LAUNCH_EVENTS_H_
#define CLIENT_TELEMETRY_LAUNCH_EVENTS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/values.h"
#include "client/access_controller.h"
#include "client/default_browser.h"

namespace phi_client {

class Telemetry;

// The launch's analytics events and the activation's throttled Application
// Opened. Mac:
// AppControlle+LaunchInfo.swift (LI below) and AppController.swift:368-374.

// The version and build the last launch recorded: Mac's keys
// (ApplicationVersionEventTracker, LI:69-70), the posthog-ios SDK's own.
inline constexpr StringSettingKey kPosthogVersionKey{"PHGVersionKey"};
inline constexpr StringSettingKey kPosthogBuildKey{"PHGBuildKeyV2"};
// When Application Opened was last sent: Mac's key (LI:25). Linux keeps the
// unix time in milliseconds as decimal text (an IntSettingKey is 32 bits);
// text that does not parse counts as never sent.
inline constexpr StringSettingKey kApplicationOpenedLastEmission{
    "posthogApplicationOpenedLastEmission"};
// At most one activation-driven Application Opened an hour (LI:22).
inline constexpr int64_t kApplicationOpenedMinimumIntervalMs =
    int64_t{3600} * 1000;

// One event to capture.
struct LaunchEvent {
  std::string event;
  base::DictValue properties;
};

// Mac ApplicationVersionEventTracker.consumeLaunch (LI:88-115): no recorded
// build -> Application Installed; the same build -> nothing; another build
// -> Application Updated with the previous version and build. Records
// `version` and `build` whenever it returns an event. `build` is sent as an
// int when it parses as one, else as the text (LI:117-121).
std::optional<LaunchEvent> ConsumeLaunchVersion(GlobalPreferences& preferences,
                                                std::string_view version,
                                                std::string_view build);

// Mac ApplicationOpenedThrottle.shouldEmit (LI:43-46): never sent, or sent
// at least kApplicationOpenedMinimumIntervalMs before `now_ms`.
bool ApplicationOpenedDue(const GlobalPreferences& preferences, int64_t now_ms);
// Mac recordEmission (LI:52-54).
void RecordApplicationOpened(GlobalPreferences& preferences, int64_t now_ms);

// Mac captureUserDefaultsSnapshot (LI:437-497), limited to the settings
// Linux has. is_phi_default_browser only when `default_browser` has been
// read (as Windows
// phi_client_analytics.cc:65); the default browser's name and id never.
base::DictValue UserDefaultsSnapshotProperties(
    const GlobalPreferences& preferences,
    DefaultBrowserState default_browser);

// What the launch's events read of the start: the resolved access state,
// the default browser as far as it was read, the wall clock.
struct LaunchFacts {
  bool is_guest = false;
  DefaultBrowserState default_browser = DefaultBrowserState::kUnknown;
  int64_t now_ms = 0;
};
// The launch's events, in Mac's order (AppController.swift:371-374):
// Application Installed or Updated, Application Opened (its time recorded,
// LI:368), user_defaults_snapshot. Nothing is recorded in the preferences
// when `telemetry` is not configured (Mac does all of it only with PostHog
// set up, AppController.swift:320-377).
void CaptureLaunchEvents(Telemetry& telemetry,
                         GlobalPreferences& preferences,
                         const LaunchFacts& facts);

// An application activation (Mac captureApplicationOpenedIfDue, LI:377-380):
// Application Opened with from_background true when it is due; its time is
// recorded. Nothing when `telemetry` is not configured.
void CaptureApplicationOpenedIfDue(Telemetry& telemetry,
                                   GlobalPreferences& preferences,
                                   bool is_guest,
                                   int64_t now_ms);

}  // namespace phi_client

#endif  // CLIENT_TELEMETRY_LAUNCH_EVENTS_H_
