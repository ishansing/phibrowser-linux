// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_RECENT_HISTORY_H_
#define CLIENT_RECENT_HISTORY_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// A tab the framework can restore (SearchTabsDataJson, "recentlyClosed").
struct ClosedTab {
  int64_t session_id = 0;
  std::string title;  // may be ""
  std::string url;
};

// The first `limit` restorable entries of the document SearchTabsDataJson
// returns, in the framework's order (newest first). An entry without a
// positive numeric sessionId or without a string url is left out; text that
// is not that document gives nothing.
std::vector<ClosedTab> ParseRecentlyClosed(std::string_view search_tabs_json,
                                           size_t limit);

// How many entries Mac's menu lists (history_menu_bridge.mm:68).
inline constexpr size_t kRecentlyClosedMenuCount = 10;

// A page the user visited (PhiLinuxShellHost::RecentVisitedPagesJson).
struct VisitedPage {
  std::string title;  // may be ""
  std::string url;
};

// The first `limit` pages of the array RecentVisitedPagesJson returns
// ([{"url","title","visitTime"}], newest first). An entry without a
// non-empty string url is left out; text that is not that array gives
// nothing.
std::vector<VisitedPage> ParseRecentVisited(std::string_view json,
                                            size_t limit);

// How many pages Mac's menu lists (history_menu_bridge.mm:64-65).
inline constexpr size_t kRecentVisitedMenuCount = 15;

// How wide a menu title may be, in width units (ASCII 1, wide 2). Mac
// elides to 400 points with a measured font; the page cannot be asked for
// the width here, so this is the count that a 13 px menu font fills.
inline constexpr size_t kMenuTitleMaxUnits = 56;

// Shortens `utf8` in the middle with U+2026 to kMenuTitleMaxUnits.
std::string ElideMiddle(std::string_view utf8);

}  // namespace phi_client

#endif  // CLIENT_RECENT_HISTORY_H_
