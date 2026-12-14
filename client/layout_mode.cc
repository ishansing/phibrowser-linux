// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/layout_mode.h"

#include <optional>
#include <string_view>

#include "client/access_controller.h"

namespace phi_client {

const char* LayoutModeName(LayoutMode mode) {
  switch (mode) {
    case LayoutMode::kPerformance:
      return "performance";
    case LayoutMode::kBalanced:
      return "balanced";
  }
  return "performance";
}

std::optional<LayoutMode> LayoutModeFromName(std::string_view name) {
  for (LayoutMode mode : {LayoutMode::kPerformance, LayoutMode::kBalanced}) {
    if (name == LayoutModeName(mode)) {
      return mode;
    }
  }
  return std::nullopt;
}

LayoutMode ReadLayoutMode(const GlobalPreferences& preferences) {
  return LayoutModeFromName(preferences.StringSetting(kLayoutMode))
      .value_or(kDefaultLayoutMode);
}

void StoreLayoutMode(GlobalPreferences& preferences, LayoutMode mode) {
  preferences.SetStringSetting(kLayoutMode, LayoutModeName(mode));
}

}  // namespace phi_client
