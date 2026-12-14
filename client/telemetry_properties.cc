// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/telemetry_properties.h"

#include <sys/utsname.h>

#include <string>

#include "base/values.h"
#include "client/channel.h"
#include "client/layout_mode.h"
#include "client/phi_version.h"

namespace phi_client {

base::DictValue TelemetrySenderProperties() {
  base::DictValue properties;
  properties.Set("$lib", "phibrowser-linux");
  properties.Set("$lib_version", kPhiVersion);
  properties.Set("$app_version", kPhiVersion);
  properties.Set("$app_build", kPhiBuild);
  properties.Set("$app_namespace", TelemetryAppNamespace(kCanaryChannel));
  properties.Set("$os", "Linux");
  // The kernel release, as Windows sends its OS version.
  struct utsname names = {};
  properties.Set("$os_version", uname(&names) == 0 && names.release[0] != '\0'
                                    ? names.release
                                    : "unknown");
  properties.Set("$device_type", "Desktop");
  return properties;
}

std::string TelemetryAppNamespace(bool canary_channel) {
  return canary_channel ? "com.phibrowser.canary.linux"
                        : "com.phibrowser.linux";
}

base::DictValue ApplicationOpenedAtLaunchProperties(LayoutMode layout_mode,
                                                    bool is_guest) {
  base::DictValue properties;
  properties.Set("from_background", false);
  properties.Set("version", kPhiVersion);
  properties.Set("build", kPhiBuild);
  properties.Set("layout_mode", LayoutModeName(layout_mode));
  properties.Set("ai_enabled", false);
  properties.Set("is_guest_mode", is_guest);
  return properties;
}

base::DictValue ApplicationOpenedAfterLaunchProperties(LayoutMode layout_mode,
                                                       bool is_guest) {
  base::DictValue properties;
  properties.Set("from_background", true);
  properties.Set("layout_mode", LayoutModeName(layout_mode));
  properties.Set("ai_enabled", false);
  properties.Set("is_guest_mode", is_guest);
  return properties;
}

}  // namespace phi_client
