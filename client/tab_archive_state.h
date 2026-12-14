// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TAB_ARCHIVE_STATE_H_
#define CLIENT_TAB_ARCHIVE_STATE_H_

#include <cstdint>
#include <map>
#include <string_view>

namespace phi_client {

// One row of PhiFramework::TabArchiveStateJson (phi_framework_api.h:
// 2196-2205): what Auto Archive reads about a strip tab.
struct TabArchiveTabState {
  // Time since the tab was last active or interacted with; negative is
  // unknown (the framework's -1).
  int64_t elapsed_ms = -1;
  bool audible = false;
  bool capturing = false;  // Camera or microphone.
  bool sharing = false;    // Window, display or tab capture, or mirrored.
  bool fullscreen = false;
};

// The rows of `json` by tab id. A row without a whole-number id is skipped;
// a missing or malformed field reads as its default (unknown, false). Text
// that is not a JSON array gives no rows.
std::map<int32_t, TabArchiveTabState> ReadTabArchiveStates(
    std::string_view json);

}  // namespace phi_client

#endif  // CLIENT_TAB_ARCHIVE_STATE_H_
