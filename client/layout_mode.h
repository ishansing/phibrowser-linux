// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LAYOUT_MODE_H_
#define CLIENT_LAYOUT_MODE_H_

#include <optional>
#include <string_view>

#include "client/access_controller.h"

namespace phi_client {

// The Phi window's layout (Mac enum LayoutMode, PhiPreferences.swift:30-33).
// Linux builds two of Mac's three: Comfortable is not built.
//   kPerformance: vertical tabs, the address bar in the sidebar (Linux's
//                 layout before the Balanced work).
//   kBalanced:    vertical tabs, a web header above the web content.
enum class LayoutMode {
  kPerformance,
  kBalanced,
};

// The mode of a user who has not chosen one: the ONE place the default is
// written. Balanced, as on Mac (SyncableSettings.swift:160):
// a user without the stored key, new or existing, reads Balanced; one who
// chose Performance keeps it. Nothing is migrated or written at start.
inline constexpr LayoutMode kDefaultLayoutMode = LayoutMode::kBalanced;

// The stored and sent names (Mac LayoutMode's raw values, which Windows
// keeps too, phi_app_model.cc:78, :399): "performance", "balanced".
const char* LayoutModeName(LayoutMode mode);
// nullopt for any other text ("comfortable" among them).
std::optional<LayoutMode> LayoutModeFromName(std::string_view name);

// The mode stored in the global preferences (key kLayoutMode). A missing key
// or a value this client does not know reads as kDefaultLayoutMode; reading
// never writes, so an unknown value stays in the file until the user chooses
// a mode (Mac loadLayoutMode falls back the same way,
// PhiPreferences.swift:383-402).
LayoutMode ReadLayoutMode(const GlobalPreferences& preferences);
// Stores `mode` at once (Mac saveLayoutMode, PhiPreferences.swift:404-407).
void StoreLayoutMode(GlobalPreferences& preferences, LayoutMode mode);

}  // namespace phi_client

#endif  // CLIENT_LAYOUT_MODE_H_
