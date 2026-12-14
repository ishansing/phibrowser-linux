// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_model.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_tab_backend.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::WindowChangeReason;

constexpr int64_t kWindow = 7;

TabItem Item(int32_t id, const char* url, const char* title = "t") {
  TabItem item;
  item.id = id;
  item.url = url;
  item.title = title;
  return item;
}

TabsSnapshot Snap(std::initializer_list<TabItem> items) {
  TabsSnapshot snapshot;
  snapshot.items = items;
  return snapshot;
}

class TabModelTest : public testing::Test {
 protected:
  TabModelTest() { model_.SetBackend(&backend_); }

  uint32_t Rev(size_t index) const {
    return model_.state().items[index].favicon;
  }

  FakeTabBackend backend_;
  TabModel model_;
};

// A snapshot whose active tab was a Reader page keeps the
// navigation state the window showed (the framework's was the Reader
// page's); a first snapshot of a window has only the origin row's.
TEST_F(TabModelTest, ASurfacesNavigationStateKeepsTheOneShown) {
  TabsSnapshot first = Snap({Item(1, "https://a/")});
  first.items[0].active = true;
  first.nav.url = "https://a/";
  first.nav.can_go_back = true;
  model_.Apply(kWindow, first, WindowChangeReason::kTabs);
  TabsSnapshot surface = Snap({Item(1, "https://a/")});
  surface.items[0].active = true;
  surface.nav.url = "https://a/";
  surface.nav_of_surface = true;
  model_.Apply(kWindow, surface, WindowChangeReason::kTabs);
  EXPECT_TRUE(model_.state().nav.can_go_back);
  model_.Apply(kWindow + 1, surface, WindowChangeReason::kTabs);
  EXPECT_FALSE(model_.state().nav.can_go_back);
  EXPECT_EQ("https://a/", model_.state().nav.url);
}

// The origin's colour is not the surface's page: a surface's snapshot
// keeps the navigation state shown, without its page colour.
TEST_F(TabModelTest, ASurfacesNavigationStateHasNoPageColour) {
  TabsSnapshot first = Snap({Item(1, "https://a/")});
  first.items[0].active = true;
  first.nav.url = "https://a/";
  first.nav.page_color = "#1e3a5f";
  model_.Apply(kWindow, first, WindowChangeReason::kTabs);
  EXPECT_EQ("#1e3a5f", model_.state().nav.page_color);
  TabsSnapshot surface = first;
  surface.nav = NavState();
  surface.nav_of_surface = true;
  model_.Apply(kWindow, surface, WindowChangeReason::kTabs);
  EXPECT_EQ("https://a/", model_.state().nav.url);
  EXPECT_EQ("", model_.state().nav.page_color);
}

// A page colour change (kPageColor) changes the colour only.
TEST_F(TabModelTest, SetPageColorChangesTheColourOfItsWindowOnly) {
  TabsSnapshot first = Snap({Item(1, "https://a/")});
  first.items[0].active = true;
  first.nav.url = "https://a/";
  model_.Apply(kWindow, first, WindowChangeReason::kTabs);
  const TabsSnapshot before = model_.state();
  model_.SetPageColor(kWindow + 1, "#f0f0f0");
  EXPECT_EQ("", model_.state().nav.page_color);
  model_.SetPageColor(kWindow, "#f0f0f0");
  EXPECT_EQ("#f0f0f0", model_.state().nav.page_color);
  TabsSnapshot expected = before;
  expected.nav.page_color = "#f0f0f0";
  EXPECT_EQ(expected.items, model_.state().items);
  EXPECT_EQ(expected.nav, model_.state().nav);
}

TEST_F(TabModelTest, LoadReadsTheWindowAndEveryFavicon) {
  backend_.windows[kWindow] = Snap(
      {Item(1, "https://a/"), Item(2, "https://b/"), Item(3, "https://c/")});
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  backend_.favicons[3] = SolidFavicon(16, 16, 20);
  model_.Load(kWindow);
  EXPECT_EQ(kWindow, model_.window());
  ASSERT_EQ(3u, model_.state().items.size());
  EXPECT_EQ("https://b/", model_.state().items[1].url);
  EXPECT_EQ(1u, Rev(0));
  EXPECT_EQ(0u, Rev(1));  // The framework has no favicon for tab 2.
  EXPECT_EQ(1u, Rev(2));
  EXPECT_EQ(1, backend_.favicon_reads[1]);
  EXPECT_EQ(1, backend_.favicon_reads[2]);
  EXPECT_EQ(1, backend_.favicon_reads[3]);
}

TEST_F(TabModelTest, LoadOfAnUnknownWindowIsAnEmptyListOfThatWindow) {
  model_.Load(99);
  EXPECT_EQ(99, model_.window());
  EXPECT_TRUE(model_.state().items.empty());
}

TEST_F(TabModelTest, LoadWithoutABackendIsEmpty) {
  TabModel bare;
  bare.Load(kWindow);
  EXPECT_TRUE(bare.state().items.empty());
  TabsSnapshot snapshot = Snap({Item(1, "https://a/")});
  bare.Apply(kWindow, snapshot, WindowChangeReason::kTabs);
  EXPECT_TRUE(bare.state().items.empty());
}

TEST_F(TabModelTest, LoadOfWindowZeroClears) {
  backend_.windows[kWindow] = Snap({Item(1, "https://a/")});
  model_.Load(kWindow);
  ASSERT_EQ(1u, model_.state().items.size());
  model_.Load(0);
  EXPECT_EQ(0, model_.window());
  EXPECT_TRUE(model_.state().items.empty());
}

TEST_F(TabModelTest, ClearKeepsCountingTheFaviconRevisions) {
  backend_.windows[kWindow] = Snap({Item(1, "https://a/")});
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Load(kWindow);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  backend_.favicons[1] = SolidFavicon(16, 16, 11);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  ASSERT_EQ(2u, Rev(0));
  model_.Clear();
  EXPECT_EQ(0, model_.window());
  model_.Load(kWindow);  // Same tab id again: the page cached 1 and 2 already.
  EXPECT_EQ(3u, Rev(0));
}

// The shell page keeps /favicon/<tab>/<revision>.png for the life of
// its document, so a revision must never name two different images. Leaving a
// Space (another window presented) and coming back used to count from 1 again.
TEST_F(TabModelTest, ARevisionIsNotReusedAfterTheWindowWasLeftAndShownAgain) {
  backend_.windows[kWindow] = Snap({Item(1, "https://a/")});
  backend_.windows[8] = Snap({Item(2, "https://other/")});
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Load(kWindow);
  ASSERT_EQ(1u, Rev(0));
  backend_.favicons[1] = SolidFavicon(16, 16, 11);  // The page navigated.
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  ASSERT_EQ(2u, Rev(0));
  model_.Load(8);
  model_.Load(kWindow);
  EXPECT_EQ(3u, Rev(0));  // Not 1: that name holds the first image.
}

TEST_F(TabModelTest, SamePixelsKeepTheRevisionChangedPixelsBumpIt) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  backend_.favicons[2] = SolidFavicon(16, 16, 50);
  model_.Apply(kWindow, Snap({Item(1, "https://a/"), Item(2, "https://b/")}),
               WindowChangeReason::kBulk);
  ASSERT_EQ(1u, Rev(0));
  ASSERT_EQ(1u, Rev(1));

  model_.Apply(kWindow, Snap({Item(1, "https://a/"), Item(2, "https://b/")}),
               WindowChangeReason::kFaviconReady);
  EXPECT_EQ(1u, Rev(0));
  EXPECT_EQ(1u, Rev(1));

  backend_.favicons[2] = SolidFavicon(16, 16, 51);
  model_.Apply(kWindow, Snap({Item(1, "https://a/"), Item(2, "https://b/")}),
               WindowChangeReason::kFaviconReady);
  EXPECT_EQ(1u, Rev(0));
  EXPECT_EQ(2u, Rev(1));
}

TEST_F(TabModelTest, SizeCountsAsPixels) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  // 256 pixels as 32 x 8 are the same bytes but not the same image.
  FaviconBitmap reshaped = backend_.favicons[1];
  reshaped.width = 32;
  reshaped.height = 8;
  backend_.favicons[1] = reshaped;
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  EXPECT_EQ(2u, Rev(0));
}

TEST_F(TabModelTest, RevisionIsZeroWhileThereIsNoFaviconAndNeverReused) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  ASSERT_EQ(1u, Rev(0));
  backend_.favicons.erase(1);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  EXPECT_EQ(0u, Rev(0));
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kFaviconReady);
  EXPECT_EQ(2u, Rev(0));  // Not 1 again: the page cached 1 for another life.
}

TEST_F(TabModelTest, ARevisionIsNotReusedByATabThatLeftTheListAndCameBack) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  ASSERT_EQ(1u, Rev(0));
  model_.Apply(kWindow, Snap({Item(2, "https://b/")}),
               WindowChangeReason::kBulk);
  backend_.favicons[1] = SolidFavicon(16, 16, 11);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  EXPECT_EQ(2u, Rev(0));
}

TEST_F(TabModelTest, InvalidBitmapsCountAsNone) {
  FaviconBitmap empty;
  backend_.favicons[1] = empty;
  FaviconBitmap short_buffer = SolidFavicon(16, 16, 1);
  short_buffer.bgra.resize(10);
  backend_.favicons[2] = short_buffer;
  FaviconBitmap negative = SolidFavicon(2, 2, 1);
  negative.width = -2;
  backend_.favicons[3] = negative;
  model_.Apply(kWindow,
               Snap({Item(1, "https://a/"), Item(2, "https://b/"),
                     Item(3, "https://c/")}),
               WindowChangeReason::kBulk);
  EXPECT_EQ(0u, Rev(0));
  EXPECT_EQ(0u, Rev(1));
  EXPECT_EQ(0u, Rev(2));
}

// The work is capped: only tabs that may have a new favicon are read.
TEST_F(TabModelTest, ATitleChangeReadsNoFavicons) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  backend_.favicons[2] = SolidFavicon(16, 16, 20);
  model_.Apply(kWindow, Snap({Item(1, "https://a/"), Item(2, "https://b/")}),
               WindowChangeReason::kBulk);
  backend_.favicon_reads.clear();
  for (WindowChangeReason reason :
       {WindowChangeReason::kNavigation, WindowChangeReason::kTabs,
        WindowChangeReason::kAudio, WindowChangeReason::kGroups,
        WindowChangeReason::kSplits}) {
    model_.Apply(
        kWindow,
        Snap({Item(1, "https://a/", "new title"), Item(2, "https://b/")}),
        reason);
  }
  EXPECT_TRUE(backend_.favicon_reads.empty());
  EXPECT_EQ("new title", model_.state().items[0].title);
  EXPECT_EQ(1u, Rev(0));
  EXPECT_EQ(1u, Rev(1));
}

TEST_F(TabModelTest, ANewTabAndAChangedUrlAndATabWithoutFaviconAreRead) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  backend_.favicons[2] = SolidFavicon(16, 16, 20);
  model_.Apply(kWindow,
               Snap({Item(1, "https://a/"), Item(2, "https://b/"),
                     Item(3, "https://c/")}),
               WindowChangeReason::kBulk);  // Tab 3 has none.
  backend_.favicon_reads.clear();
  backend_.favicons[2] = SolidFavicon(16, 16, 21);
  backend_.favicons[3] = SolidFavicon(16, 16, 30);
  backend_.favicons[4] = SolidFavicon(16, 16, 40);
  model_.Apply(kWindow,
               Snap({Item(1, "https://a/"), Item(2, "https://b2/"),
                     Item(3, "https://c/"), Item(4, "https://d/")}),
               WindowChangeReason::kNavigation);
  EXPECT_EQ(0u, backend_.favicon_reads.count(1));  // Unchanged: not read.
  EXPECT_EQ(1, backend_.favicon_reads[2]);         // Its url changed.
  EXPECT_EQ(1, backend_.favicon_reads[3]);         // It had none.
  EXPECT_EQ(1, backend_.favicon_reads[4]);         // It is new.
  EXPECT_EQ(1u, Rev(0));
  EXPECT_EQ(2u, Rev(1));
  EXPECT_EQ(1u, Rev(2));
  EXPECT_EQ(1u, Rev(3));
}

TEST_F(TabModelTest, FaviconReadyAndBulkReadEveryTab) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  backend_.favicons[2] = SolidFavicon(16, 16, 20);
  const TabsSnapshot two = Snap({Item(1, "https://a/"), Item(2, "https://b/")});
  model_.Apply(kWindow, two, WindowChangeReason::kBulk);
  backend_.favicon_reads.clear();
  model_.Apply(kWindow, two, WindowChangeReason::kFaviconReady);
  EXPECT_EQ(1, backend_.favicon_reads[1]);
  EXPECT_EQ(1, backend_.favicon_reads[2]);
  backend_.favicon_reads.clear();
  model_.Apply(kWindow, two, WindowChangeReason::kBulk);
  EXPECT_EQ(1, backend_.favicon_reads[1]);
  EXPECT_EQ(1, backend_.favicon_reads[2]);
}

TEST_F(TabModelTest, PageColorReadsNothingEither) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  backend_.favicon_reads.clear();
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kPageColor);
  EXPECT_TRUE(backend_.favicon_reads.empty());
}

TEST_F(TabModelTest, AClosedTabsFaviconPixelsAreForgottenButNotItsNumbers) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  model_.Apply(kWindow, Snap({}), WindowChangeReason::kTabs);
  EXPECT_TRUE(model_.state().items.empty());
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kTabs);
  EXPECT_EQ(2u, Rev(0));  // Read again, and 1 may still be cached by the page.
}

TEST_F(TabModelTest, AnotherWindowStartsOver) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  model_.Apply(kWindow, Snap({Item(1, "https://a/")}),
               WindowChangeReason::kBulk);
  backend_.favicon_reads.clear();
  // Same tab id in another window (a test construct; the framework's ids are
  // unique): every tab is read as for a Load.
  model_.Apply(8, Snap({Item(1, "https://a/")}), WindowChangeReason::kAudio);
  EXPECT_EQ(8, model_.window());
  EXPECT_EQ(1, backend_.favicon_reads[1]);
}

TEST_F(TabModelTest, NavStateIsKept) {
  TabsSnapshot snapshot = Snap({Item(1, "https://a/")});
  snapshot.nav.url = "https://a/";
  snapshot.nav.can_go_back = true;
  snapshot.nav.loading = true;
  model_.Apply(kWindow, snapshot, WindowChangeReason::kNavigation);
  EXPECT_EQ("https://a/", model_.state().nav.url);
  EXPECT_TRUE(model_.state().nav.can_go_back);
  EXPECT_FALSE(model_.state().nav.can_go_forward);
  EXPECT_TRUE(model_.state().nav.loading);
}

// The Not secure cue is read from the backend for a web page's address
// when the window changes, and for nothing else.
TEST_F(TabModelTest, TheNotSecureCueIsReadForAWebPage) {
  backend_.not_secure[kWindow] = "http";
  TabsSnapshot snapshot = Snap({Item(1, "http://a/")});
  snapshot.nav.url = "http://a/";
  model_.Apply(kWindow, snapshot, WindowChangeReason::kNavigation);
  EXPECT_EQ("http", model_.state().nav.not_secure);
  snapshot.nav.url = "https://a/";
  model_.Apply(kWindow, snapshot, WindowChangeReason::kNavigation);
  EXPECT_EQ("http", model_.state().nav.not_secure);
}

TEST_F(TabModelTest, TheNotSecureCueIsNotReadForAnInternalPage) {
  backend_.not_secure[kWindow] = "http";
  TabsSnapshot snapshot = Snap({Item(1, "chrome://version/")});
  snapshot.nav.url = "chrome://version/";
  snapshot.nav.not_secure = "cert";  // Whatever the framework's copy said.
  model_.Apply(kWindow, snapshot, WindowChangeReason::kNavigation);
  EXPECT_EQ("", model_.state().nav.not_secure);
  for (const std::string& call : backend_.calls) {
    EXPECT_EQ(std::string::npos, call.find("not_secure")) << call;
  }
}

// The favicon read may call the client back (the model is the client's): the
// newer snapshot is what stays.
TEST_F(TabModelTest, ANewerApplyDuringTheFaviconReadWins) {
  backend_.favicons[1] = SolidFavicon(16, 16, 10);
  bool reentered = false;
  backend_.on_call = [&](const std::string& call) {
    if (call.compare(0, 7, "favicon") == 0 && !reentered) {
      reentered = true;
      model_.Apply(kWindow, Snap({Item(1, "https://a/", "newer")}),
                   WindowChangeReason::kNavigation);
    }
  };
  model_.Apply(kWindow, Snap({Item(1, "https://a/", "older")}),
               WindowChangeReason::kBulk);
  ASSERT_TRUE(reentered);
  ASSERT_EQ(1u, model_.state().items.size());
  EXPECT_EQ("newer", model_.state().items[0].title);
  EXPECT_EQ(1u, Rev(0));
}

// Mac Tab.swift:531-538, BrowserState.swift:3735-3737, :6953: a tab whose
// address (the visible one, Mac's tab.url) is on the History route is named
// "History" (HistoryRoute.swift:16-20); another keeps its page's title.
TEST_F(TabModelTest, ATabOnTheHistoryRouteIsNamedHistory) {
  TabsSnapshot snapshot =
      Snap({Item(1, "chrome://history/", "Chromium's title"),
            Item(2, "https://a/", "A"), Item(3, "chrome://history/", "Old")});
  snapshot.items[0].visible_url = "chrome://history/archived";
  snapshot.items[1].visible_url = "https://a/";
  // Committed on the route, but the tab now shows another address.
  snapshot.items[2].visible_url = "https://b/";
  model_.Apply(kWindow, snapshot, WindowChangeReason::kTabs);
  EXPECT_EQ(model_.state().items[0].title, "History");
  EXPECT_EQ(model_.state().items[1].title, "A");
  EXPECT_EQ(model_.state().items[2].title, "Old");
}

// Mac applies the name with no Incognito guard (Tab.swift:531-538).
TEST_F(TabModelTest, AHistoryTabInAnIncognitoSpaceIsNamedHistoryToo) {
  model_.SetIncognitoSpace(true);
  TabsSnapshot snapshot = Snap({Item(1, "chrome://history/", "")});
  snapshot.items[0].visible_url = "chrome://history/";
  model_.Apply(kWindow, snapshot, WindowChangeReason::kTabs);
  EXPECT_EQ(model_.state().items[0].title, "History");
}

}  // namespace
}  // namespace phi_client
