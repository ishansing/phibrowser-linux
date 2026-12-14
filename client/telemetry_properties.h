// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TELEMETRY_PROPERTIES_H_
#define CLIENT_TELEMETRY_PROPERTIES_H_

#include <string>

#include "base/values.h"
#include "client/layout_mode.h"

namespace phi_client {

// The analytics properties that name this build. Computed here, in a
// top-level file, because only these see the stamped build number and the
// release channel (build-client.py gives client/store/ neither).

// PostHog's own keys, as its SDKs set them (Windows
// PhiTelemetry::SenderProperties, phi_telemetry.cc:420-445): $lib,
// $lib_version, $app_version, $app_build, $app_namespace, $os, $os_version
// (the kernel release), $device_type.
base::DictValue TelemetrySenderProperties();

// The namespace carries the channel as the Mac bundle id does (Windows'
// pattern, phi_telemetry.cc:431-437).
std::string TelemetryAppNamespace(bool canary_channel);

// Application Opened at launch: Mac captureApplicationOpened
// (AppControlle+LaunchInfo.swift:357-370: from_background false, version,
// build as text) with the beforeSend enrichment (AppController.swift:
// 344-347: layout_mode, ai_enabled, is_guest_mode). ai_enabled is false:
// Linux has no AI features (Windows does the same,
// phi_client_analytics.cc:26-29).
base::DictValue ApplicationOpenedAtLaunchProperties(LayoutMode layout_mode,
                                                    bool is_guest);

// Application Opened on an activation: Mac
// captureApplicationOpened(fromBackground: true) sends from_background true
// and neither version nor build (AppControlle+LaunchInfo.swift:357-367),
// with the same enrichment.
base::DictValue ApplicationOpenedAfterLaunchProperties(LayoutMode layout_mode,
                                                       bool is_guest);

}  // namespace phi_client

#endif  // CLIENT_TELEMETRY_PROPERTIES_H_
