// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/framework_tab_backend.h"

#include <cstdint>
#include <string>
#include <vector>

#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The database question is the Linux shell interface's, not the framework's.
TEST(FrameworkTabBackendTest, AStoredFaviconIsAskedOfTheShellHost) {
  FrameworkTabBackend backend;
  EXPECT_EQ(backend.QueryStoredFavicon(7, "https://a/"), 0);
  FakeShellHost host;
  backend.SetShellHost(&host);
  EXPECT_EQ(backend.QueryStoredFavicon(7, "https://a/"), 1);
  EXPECT_EQ(host.stored_favicons_asked,
            (std::vector<std::string>{"7 https://a/"}));
}

// Before OnFrameworkReady (and in the load test, which passes none) every
// call fails safely.
TEST(FrameworkTabBackendTest, WithoutAFrameworkEveryCallFails) {
  FrameworkTabBackend backend;
  TabsSnapshot snapshot;
  snapshot.nav.url = "untouched";
  EXPECT_FALSE(backend.Snapshot(1, &snapshot));
  EXPECT_EQ("untouched", snapshot.nav.url);
  EXPECT_FALSE(backend.ActivateTab(1, 2));
  EXPECT_FALSE(backend.CloseTab(1, 2));
  EXPECT_FALSE(backend.SetTabMuted(1, 2, true));
  EXPECT_FALSE(backend.GoBack(1));
  EXPECT_FALSE(backend.GoForward(1));
  EXPECT_FALSE(backend.Reload(1));
  EXPECT_FALSE(backend.Stop(1));
  backend.Navigate(1, "text");  // Nothing to observe: must not crash.
  backend.StartOmniboxQuery(1, "text", false);
  backend.StopOmniboxQuery(1);
  backend.DeleteOmniboxMatch(1, 0);
  EXPECT_EQ("", backend.KeywordSearchUrl(1, "bing.com", "x"));
  EXPECT_FALSE(backend.KeywordSpaceShortcutEnabled(1));
  EXPECT_FALSE(
      backend.OpenOmniboxMatch(1, 0, OmniboxDisposition::kSwitchToTab));
  FaviconBitmap bitmap;
  bitmap.width = 5;
  EXPECT_FALSE(backend.FaviconBgra(1, 2, &bitmap));
  EXPECT_EQ("", backend.SearchTabsJson(1));
  EXPECT_FALSE(backend.OpenRecentlyClosed(1, 2));
  EXPECT_FALSE(backend.ActivateSearchTab(2));
  EXPECT_EQ("", backend.SiteMenu(1));
  EXPECT_FALSE(backend.ClearSiteData(1, true));
  EXPECT_FALSE(backend.SetSiteContentBlocking(1, true));
  EXPECT_FALSE(backend.ShowSiteCertificate(1));
  EXPECT_EQ("", backend.ExtensionsJson(1));
  EXPECT_FALSE(
      backend.ExtensionIcon("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &bitmap));
  backend.SetExtensionPinned(1, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", true);
  EXPECT_EQ(5, bitmap.width);
  // The split wrappers (with the layout and the ratio).
  EXPECT_EQ("", backend.CreateSplit(1, 2, 3, true));
  EXPECT_FALSE(backend.SetSplitRatio(1, "s", 0.3));
  EXPECT_FALSE(backend.SetSplitLayout(1, "s", true));
  EXPECT_FALSE(backend.AddTabToSplit(1, "s", 2, 1));
  EXPECT_FALSE(backend.RemoveTabFromSplit(1, 2));
  EXPECT_FALSE(backend.MoveTabInSplit(1, 2, 0));
  EXPECT_EQ(std::vector<int32_t>({0, 0}),
            backend.OpenBackgroundTabs(
                1, {{"http://a/", "A"}, {"http://b/", ""}}, 0));
}

// One RestoreTabs batch for several pages (Mac BrowserState.swift:6711-6719):
// keys that are no tab ids (all-digit keys are looked up as closed tabs,
// phi_framework_impl.cc DedupeRestoredTabs), each page's URL and title, and
// the anchor AFTER the pages: TabsProxy::RestoreTabs puts leading pages
// before the first live tab that follows them (tabs_proxy.cc:2837-2866).
TEST(BackgroundTabsOrderJsonTest, PagesThenTheAnchor) {
  EXPECT_TRUE(
      JsonEq(R"([{"key":"h0","url":"http://a/","title":"A \"1\""},)"
             R"({"key":"h1","url":"file:///b","title":""},{"tabId":7}])",
             BackgroundTabsOrderJson(
                 {{"http://a/", "A \"1\""}, {"file:///b", ""}}, 7)));
}

// No anchor: the pages go at the end of the strip.
TEST(BackgroundTabsOrderJsonTest, NoAnchorAtTheEnd) {
  EXPECT_TRUE(JsonEq(R"([{"key":"h0","url":"http://a/","title":"A"}])",
                     BackgroundTabsOrderJson({{"http://a/", "A"}}, 0)));
}

// The answer maps each key to its new tab; a page it does not name did not
// open, and an answer that cannot be read opened nothing.
TEST(BackgroundTabIdsTest, EachPagesTabOrZero) {
  EXPECT_EQ(BackgroundTabIds(R"({"h0":41,"h2":43})", 3),
            (std::vector<int32_t>{41, 0, 43}));
  EXPECT_EQ(BackgroundTabIds("{}", 2), (std::vector<int32_t>{0, 0}));
  EXPECT_EQ(BackgroundTabIds("", 2), (std::vector<int32_t>{0, 0}));
  EXPECT_EQ(BackgroundTabIds(R"({"h0":"x"})", 1), (std::vector<int32_t>{0}));
}

std::vector<TabSplit> TwoSplits() {
  TabSplit first;
  first.id = "s1";
  first.tabs = {2, 3};
  TabSplit second;
  second.id = "s2";
  second.tabs = {6, 5};  // Slot order, not the order of the ids.
  return {first, second};
}

// Mac tab_groups_proxy.cc:165-188: a group call that names one pane of a
// split names every pane of it.
TEST(WidenToSplitsTest, OnePaneBringsEveryPaneInPaneOrder) {
  EXPECT_EQ(WidenToSplits(TwoSplits(), {3}), (std::vector<int32_t>{2, 3}));
  EXPECT_EQ(WidenToSplits(TwoSplits(), {5}), (std::vector<int32_t>{6, 5}));
}

TEST(WidenToSplitsTest, ATabInNoSplitIsPassedAsItIs) {
  EXPECT_EQ(WidenToSplits(TwoSplits(), {9, 1}), (std::vector<int32_t>{9, 1}));
  EXPECT_EQ(WidenToSplits({}, {2}), (std::vector<int32_t>{2}));
}

TEST(WidenToSplitsTest, TabsOfTwoSplitsBringBoth) {
  EXPECT_EQ(WidenToSplits(TwoSplits(), {3, 9, 6}),
            (std::vector<int32_t>{2, 3, 9, 6, 5}));
}

TEST(WidenToSplitsTest, APaneAndItsPartnerAreNotDoubled) {
  EXPECT_EQ(WidenToSplits(TwoSplits(), {3, 2}), (std::vector<int32_t>{2, 3}));
  EXPECT_EQ(WidenToSplits(TwoSplits(), {9, 9}), (std::vector<int32_t>{9}));
}

}  // namespace
}  // namespace phi_client
