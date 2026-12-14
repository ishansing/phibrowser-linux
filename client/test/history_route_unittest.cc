// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The History route (Mac HistoryRoute.tab(for:), HistoryRoute.swift:22-35).

#include "client/history_route.h"

#include "gtest/gtest.h"

namespace phi_client {
namespace {

TEST(HistoryRouteTest, ChromeHistoryIsTheVisits) {
  EXPECT_EQ(HistoryRouteOf("chrome://history"), HistoryRoute::kVisits);
  EXPECT_EQ(HistoryRouteOf("chrome://history/"), HistoryRoute::kVisits);
}

// HistoryRoute.swift:27-28: scheme and host compared lower-cased.
TEST(HistoryRouteTest, SchemeAndHostInAnyCase) {
  EXPECT_EQ(HistoryRouteOf("CHROME://HISTORY/"), HistoryRoute::kVisits);
  EXPECT_EQ(HistoryRouteOf("Chrome://History"), HistoryRoute::kVisits);
}

// HistoryRoute.swift:34: only the path decides; a query or a fragment does
// not.
TEST(HistoryRouteTest, AQueryOrFragmentIsStillTheVisits) {
  EXPECT_EQ(HistoryRouteOf("chrome://history/?q=fox"), HistoryRoute::kVisits);
  EXPECT_EQ(HistoryRouteOf("chrome://history#top"), HistoryRoute::kVisits);
  EXPECT_EQ(HistoryRouteOf("chrome://history/syncedTabs"),
            HistoryRoute::kVisits);
}

// HistoryRoute.swift:13, :34.
TEST(HistoryRouteTest, ArchivedIsTheArchivedTabs) {
  EXPECT_EQ(HistoryRouteOf("chrome://history/archived"),
            HistoryRoute::kArchived);
  EXPECT_EQ(HistoryRouteOf("chrome://history/archived?x=1"),
            HistoryRoute::kArchived);
  EXPECT_EQ(HistoryRouteOf("chrome://history/archived/"),
            HistoryRoute::kVisits);
}

// HistoryRoute.swift:23-25: white space around the text is dropped.
TEST(HistoryRouteTest, SurroundingWhiteSpaceIsDropped) {
  EXPECT_EQ(HistoryRouteOf("  chrome://history/\n"), HistoryRoute::kVisits);
}

// HistoryRoute.swift:25-31.
TEST(HistoryRouteTest, OtherAddressesAreNot) {
  for (const char* url :
       {"", "   ", "chrome://history-frame", "chrome://history-frame/",
        "chrome://historyx", "https://history", "https://history/",
        "chrome://user@history", "chrome://user:pw@history/",
        "chrome://history:8080/", "chrome:history", "chrome://", "history",
        "chrome://newtab/", "about:blank", "phi://history"}) {
    EXPECT_EQ(HistoryRouteOf(url), HistoryRoute::kNone) << url;
  }
}

// The downloads route: Mac isDownloadsURL (CommandDispatcher.swift:80-83):
// the scheme "chrome" and the host "downloads", both in any case, any path.
TEST(DownloadsRouteTest, ChromeDownloadsWithAnyPathIsTheRoute) {
  for (const char* url :
       {"chrome://downloads", "chrome://downloads/", "chrome://downloads/x/y",
        "CHROME://DOWNLOADS/", "Chrome://Downloads", "chrome://downloads/?q=a",
        "chrome://downloads?q=a", "chrome://downloads#top",
        " chrome://downloads/\n"}) {
    EXPECT_TRUE(IsDownloadsRoute(url)) << url;
  }
}

// The same parser as the History route: a user, a password or a port is not
// the route (Mac would accept them; such an address cannot be typed into
// Chromium's downloads page).
TEST(DownloadsRouteTest, OtherAddressesAreNot) {
  for (const char* url :
       {"", "   ", "chrome://downloads-internals", "chrome://download",
        "chrome://download/", "https://downloads", "https://downloads/",
        "chrome://user@downloads", "chrome://downloads:8080/",
        "chrome:downloads", "chrome://", "downloads", "chrome://history/",
        "phi://downloads"}) {
    EXPECT_FALSE(IsDownloadsRoute(url)) << url;
  }
  // And the History route is not the downloads route, nor the reverse.
  EXPECT_EQ(HistoryRouteOf("chrome://downloads/"), HistoryRoute::kNone);
}

}  // namespace
}  // namespace phi_client
