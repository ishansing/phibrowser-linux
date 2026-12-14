// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_HISTORY_ROUTE_H_
#define CLIENT_HISTORY_ROUTE_H_

#include <string_view>

namespace phi_client {

// Which History page a tab's address asks for (Mac HistoryRoute.tab(for:),
// HistoryRoute.swift:22-35): none, the visits, or the archived tabs.
enum class HistoryRoute { kNone, kVisits, kArchived };

// Mac's rule: surrounding white space dropped; the scheme "chrome" and the
// host "history", both in any case; no user, password or port; the path
// "/archived" is the archived tabs, any other path the visits. `phi://` is
// rewritten to `chrome://` before a navigation (edited_url.cc), so the
// framework's visible address never has it.
HistoryRoute HistoryRouteOf(std::string_view url);

// Mac HistoryRoute.archivedURL (HistoryRoute.swift:13-14): what both "View
// Archive" entries open.
inline constexpr char kArchivedHistoryUrl[] = "chrome://history/archived";

// The catalog key of the title of a tab on the route (Mac
// HistoryRoute.tabTitle, HistoryRoute.swift:16-20).
inline constexpr char kHistoryTabTitle[] = "history.tab.title";

// Whether a tab's address is the downloads page's (Mac isDownloadsURL,
// CommandDispatcher.swift:80-83): the scheme "chrome" and the host
// "downloads", both in any case, any path, read by the same rule as the
// History route (white space dropped; no user, password or port).
bool IsDownloadsRoute(std::string_view url);

// The catalog key of the title of a tab on the downloads route where the
// client's page shows (Mac's All Downloads window,
// AllDownloadsListView.swift:286).
inline constexpr char kDownloadsTabTitle[] = "downloads.all.windowTitle";

}  // namespace phi_client

#endif  // CLIENT_HISTORY_ROUTE_H_
