// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/bookmark_actions.h"
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "client/pinned_tabs.h"

#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/pinned_actions.h"
#include "client/tab_state.h"
#include "client/test/fake_bookmark_store.h"
#include "client/test/fake_pin_store.h"
#include "client/test/fake_tab_backend.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

BookmarkActions::Where At(int64_t instance = 7, const char* space = "S") {
  BookmarkActions::Where w;
  w.instance = instance;
  w.profile_id = "P";
  w.space_id = space;
  return w;
}

TabItem Tab(int id,
            const char* url,
            const char* tag = "",
            bool active = false,
            const char* title = nullptr) {
  TabItem t;
  t.id = id;
  t.url = url;
  t.title = title ? title : std::string("title ") + url;
  t.tag = tag;
  t.active = active;
  return t;
}

BookmarkNode Mark(const char* guid, const char* parent, const char* url) {
  BookmarkNode n;
  n.guid = guid;
  n.parent = parent;
  n.title = std::string("t-") + guid;
  n.url = url;
  return n;
}

BookmarkNode Folder(const char* guid, const char* parent) {
  BookmarkNode n;
  n.guid = guid;
  n.parent = parent;
  n.title = std::string("f-") + guid;
  n.folder = true;
  return n;
}

struct Fixture {
  FakeTabBackend backend;
  FakePinStore pins;
  FakeBookmarkStore store;
  PinnedActions pinned{&backend, &pins};
  BookmarkActions actions{&backend, &store, &pinned};
};

TEST(BookmarkActionsTest,
     ClickOnAClosedBookmarkOpensBindsAndDoesNotKeepLoaded) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://a/", "tag 7 9000 a"}));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"seen a"}));
}

TEST(BookmarkActionsTest, ClickOnAnOpenBookmarkSwitchesToItsTab) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.actions.Click(At(), {Tab(1, "https://x/"), Tab(2, "https://a/z", "a")},
                  "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"activate 7 2"}));
}

TEST(BookmarkActionsTest, TheOpenStateIsPerBrowser) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  // Browser 7 has the bookmark open; Browser 8 (the same Space in another
  // Phi window) has a page marked for some other record, and one unmarked.
  const std::vector<TabItem> seven = {Tab(1, "https://x/"),
                                      Tab(2, "https://a/z", "a")};
  const std::vector<TabItem> eight = {Tab(1, "https://x/"),
                                      Tab(5, "https://q/", "other")};
  EXPECT_EQ(f.actions.View(At(7), seven, "S").section.rows[0].tab, 2);
  EXPECT_EQ(f.actions.View(At(8), eight, "S").section.rows[0].tab, 0);
  // A press switches in 7 and opens in 8, each by its own list.
  f.backend.calls.clear();  // The views asked the history for icons.
  f.actions.Click(At(7), seven, "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"activate 7 2"}));
  f.backend.calls.clear();
  f.actions.Click(At(8), eight, "a");
  EXPECT_EQ(f.backend.calls.front(), "open 8 https://a/");
}

TEST(BookmarkActionsTest, ClickOnAFolderFoldsAndUnfoldsItAndOpensNothing) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://a/")};
  f.actions.Click(At(), {}, "f");
  EXPECT_EQ(f.store.expanded, (std::set<std::string>{"f"}));
  f.actions.Click(At(), {}, "f");
  EXPECT_TRUE(f.store.expanded.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, AClickOnARowOfAnotherSpaceDoesNothing) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.store.Tree("T") = {Mark("b", "", "https://b/")};
  f.actions.Click(At(), {}, "b");
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, AnOpenThatFailsLeavesNothingHiddenAndNothingBound) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.backend.actions_succeed = false;
  const std::vector<TabItem> tabs = {Tab(1, "https://x/")};
  f.actions.Click(At(), tabs, "a");
  // Only the attempt to open: no mark, no keep.
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"open 7 https://a/"}));
  // And no tab is hidden as half bound afterwards.
  EXPECT_TRUE(f.pinned.Binding(7, {Tab(1, "https://x/"), Tab(9, "https://n/")})
                  .empty());
}

TEST(BookmarkActionsTest, TheHeaderToggleIsKeptPerSpace) {
  Fixture f;
  f.actions.ToggleRoot(At(7, "S"));
  EXPECT_EQ(f.store.collapsed, (std::set<std::string>{"S"}));
  f.actions.ToggleRoot(At(9, "T"));
  EXPECT_EQ(f.store.collapsed, (std::set<std::string>{"S", "T"}));
  f.actions.ToggleRoot(At(7, "S"));
  EXPECT_EQ(f.store.collapsed, (std::set<std::string>{"T"}));
}

TEST(BookmarkActionsTest, AddTabMakesABookmarkAndBindsNothing) {
  Fixture f;
  const std::string guid =
      f.actions.AddTab(At(), {Tab(1, "https://x/", "", true, "X page")}, 1, "");
  EXPECT_EQ(guid, "B1");
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"create S [] https://x/ | X page"}));
  EXPECT_EQ(f.backend.CountCalls("tag"), 0);
  EXPECT_EQ(f.backend.CountCalls("close"), 0);
}

TEST(BookmarkActionsTest, AddTabKeepsTheTabsFavicon) {
  Fixture f;
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "");
  EXPECT_EQ(f.store.calls.back().substr(f.store.calls.back().size() - 6),
            " +icon");
}

TEST(BookmarkActionsTest, AddTabToAFolderPutsItAtTheEndOfThatFolder) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://a/")};
  f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "f");
  EXPECT_EQ(f.store.calls.back().rfind("create S [f] https://x/", 0), 0u);
}

TEST(BookmarkActionsTest,
     AddTabIgnoresAnUnknownTabOrAnEmptyUrlOrAFolderThatIsNone) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  EXPECT_EQ(f.actions.AddTab(At(), {Tab(1, "https://x/")}, 2, ""), "");
  EXPECT_EQ(f.actions.AddTab(At(), {Tab(1, "")}, 1, ""), "");
  // A parent that is a bookmark (or unknown) is not a folder of this Space.
  EXPECT_EQ(f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "a"), "");
  EXPECT_EQ(f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "nope"), "");
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, TheSameUrlTwiceFromTheMenuIsTwoBookmarks) {
  Fixture f;
  f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "");
  f.actions.AddTab(At(), {Tab(1, "https://x/")}, 1, "");
  EXPECT_EQ(f.store.Tree("S").size(), 2u);
}

TabSplit Split(std::vector<int32_t> tabs, bool horizontal = false) {
  TabSplit split;
  split.id = "sp";
  split.horizontal = horizontal;
  split.tabs = std::move(tabs);
  return split;
}

// Mac SplitBookmarkFields (BrowserState+Bookmark.swift:14-43): one row, the
// first pane's URL and title, the second pane and its title, side by side.
TEST(BookmarkActionsTest, AddSplitOfTwoPanesStoresOneBookmarkAndBindsNothing) {
  Fixture f;
  const std::vector<TabItem> tabs = {Tab(1, "https://a/", "", true, "A"),
                                     Tab(2, "https://b/", "", false, "B")};
  const std::string guid = f.actions.AddSplit(At(), tabs, Split({1, 2}), "");
  EXPECT_EQ(guid, "B1");
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "split S [] https://a/ | A + https://b/ | B vertical"}));
  EXPECT_EQ(f.backend.CountCalls("tag"), 0);
  EXPECT_EQ(f.backend.CountCalls("close"), 0);
  EXPECT_EQ(f.backend.CountCalls("move"), 0);
}

// The third and fourth panes go with the second (Mac splitExtraPanes); a
// title that is empty or repeats the first pane's is not stored.
TEST(BookmarkActionsTest, AddSplitOfThreeAndFourPanesKeepsSlotOrderAndTitles) {
  Fixture f;
  const std::vector<TabItem> tabs = {Tab(1, "https://a/", "", false, "Same"),
                                     Tab(2, "https://b/", "", false, "Same"),
                                     Tab(3, "https://c/", "", true, ""),
                                     Tab(4, "https://d/", "", false, "D")};
  f.actions.AddSplit(At(), tabs, Split({3, 1, 2}), "");
  f.actions.AddSplit(At(), tabs, Split({1, 4, 2, 3}), "");
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "split S [] https://c/ | https://c/ + https://a/ | Same + "
                "https://b/ | Same vertical",
                "split S [] https://a/ | Same + https://d/ | D + https://b/ | "
                " + https://c/ |  vertical"}));
}

TEST(BookmarkActionsTest, AddSplitOfAStackedSplitStoresHorizontal) {
  Fixture f;
  f.actions.AddSplit(At(), {Tab(1, "https://a/"), Tab(2, "https://b/")},
                     Split({1, 2}, /*horizontal=*/true), "");
  ASSERT_EQ(f.store.Tree("S").size(), 1u);
  EXPECT_EQ(f.store.Tree("S")[0].layout, "horizontal");
}

// Mac SplitBookmarkFields is nil unless every pane has a URL (:26-29).
TEST(BookmarkActionsTest, AddSplitWithAPaneWithoutAUrlStoresNothing) {
  Fixture f;
  EXPECT_EQ(f.actions.AddSplit(At(), {Tab(1, "https://a/"), Tab(2, " ")},
                               Split({1, 2}), ""),
            "");
  // A pane the list does not have, and a split of one pane.
  EXPECT_EQ(f.actions.AddSplit(At(), {Tab(1, "https://a/")}, Split({1, 2}), ""),
            "");
  EXPECT_EQ(f.actions.AddSplit(At(), {Tab(1, "https://a/")}, Split({1}), ""),
            "");
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, AddSplitKeepsTheFirstPanesFaviconOnly) {
  Fixture f;
  f.backend.favicons[2] = SolidFavicon(16, 16, 3);
  f.actions.AddSplit(At(), {Tab(1, "https://a/"), Tab(2, "https://b/")},
                     Split({1, 2}), "");
  f.backend.favicons[1] = SolidFavicon(16, 16, 4);
  f.actions.AddSplit(At(), {Tab(1, "https://a/"), Tab(2, "https://b/")},
                     Split({1, 2}), "");
  ASSERT_EQ(f.store.calls.size(), 2u);
  EXPECT_EQ(f.store.calls[0].find("+icon"), std::string::npos);
  EXPECT_NE(f.store.calls[1].find("+icon"), std::string::npos);
}

TEST(BookmarkActionsTest, AddSplitToAFolderPutsItAtTheEndOfThatFolderOnly) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://x/")};
  const std::vector<TabItem> tabs = {Tab(1, "https://a/"),
                                     Tab(2, "https://b/")};
  EXPECT_NE(f.actions.AddSplit(At(), tabs, Split({1, 2}), "f"), "");
  ASSERT_EQ(f.store.Tree("S").size(), 3u);
  EXPECT_EQ(f.store.Tree("S")[2].parent, "f");
  // A parent that is no folder of this Space.
  EXPECT_EQ(f.actions.AddSplit(At(), tabs, Split({1, 2}), "a"), "");
  EXPECT_EQ(f.actions.AddSplit(At(), tabs, Split({1, 2}), "nope"), "");
  EXPECT_EQ(f.store.Tree("S").size(), 3u);
}

TEST(BookmarkActionsTest, CtrlDBookmarksTheActivePageOnce) {
  Fixture f;
  const std::vector<TabItem> tabs = {Tab(1, "https://x/"),
                                     Tab(2, "https://y/", "", true)};
  EXPECT_TRUE(f.actions.AddActiveTab(At(), tabs));
  ASSERT_EQ(f.store.Tree("S").size(), 1u);
  EXPECT_EQ(f.store.Tree("S")[0].url, "https://y/");
  EXPECT_FALSE(f.actions.AddActiveTab(At(), tabs));
  EXPECT_EQ(f.store.Tree("S").size(), 1u);
}

// Ctrl+D on a shown Peek (Mac toggleBookmark, SpaceSessionController+
// Actions.swift:283-320): the page by its address and title, at the top
// level, once; no tab is bound and nothing is stored for no address.
TEST(BookmarkActionsTest, CtrlDOnAPageStoresItOnce) {
  Fixture f;
  EXPECT_TRUE(f.actions.AddPageOnce(At(), " https://p/ ", "P"));
  ASSERT_EQ(f.store.Tree("S").size(), 1u);
  EXPECT_EQ(f.store.Tree("S")[0].url, "https://p/");
  EXPECT_EQ(f.store.Tree("S")[0].title, "P");
  EXPECT_FALSE(f.actions.AddPageOnce(At(), "https://p/", "P again"));
  EXPECT_FALSE(f.actions.AddPageOnce(At(), " ", "none"));
  EXPECT_EQ(f.store.Tree("S").size(), 1u);
  EXPECT_EQ(f.backend.CountCalls("tag"), 0);
}

TEST(BookmarkActionsTest, CtrlDLooksInTheWholeTreeOfTheSpaceAndNoOther) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://y/")};
  f.store.Tree("T") = {Mark("b", "", "https://z/")};
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, "https://y/", "", true)}));
  // Another Space's bookmark does not count.
  EXPECT_TRUE(f.actions.AddActiveTab(At(), {Tab(1, "https://z/", "", true)}));
}

TEST(BookmarkActionsTest, CtrlDComparesTheTextAfterTrimmingOnly) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://y/")};
  EXPECT_FALSE(
      f.actions.AddActiveTab(At(), {Tab(1, " https://y/ ", "", true)}));
  // Another path is another page (Mac compares the stored string).
  EXPECT_TRUE(f.actions.AddActiveTab(At(), {Tab(1, "https://y/p", "", true)}));
}

TEST(BookmarkActionsTest, CtrlDThatTheStoreRefusesIsNotABookmark) {
  Fixture f;
  f.store.succeed = false;
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, "https://x/", "", true)}));
}

// The data core keeps a tab's URL in its stored form (DC
// crates/phi-core/src/url_input.rs parse; a data: page's "<" ">" as %3C
// %3E). Mac compares the tab's address through the same normalization
// (BookmarkModel.swift:949-952 findBookmark(byURL:), :957-962
// findSplitBookmark, LocalStore+Bookmark.swift:274-284): a second Ctrl+D
// adds nothing.
constexpr char kDataPage[] = "data:text/html,<h1>phi</h1>";
constexpr char kDataPageStored[] = "data:text/html,%3Ch1%3Ephi%3C/h1%3E";

TEST(BookmarkActionsTest, CtrlDFindsAPageTheStoreKeepsInItsStoredForm) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", kDataPageStored)};
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, kDataPage, "", true)}));
  EXPECT_FALSE(f.actions.AddPageOnce(At(), kDataPage, "P"));
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, CtrlDInASplitFindsAFirstPaneInItsStoredForm) {
  Fixture f;
  BookmarkNode split = Mark("s", "", kDataPageStored);
  split.panes = {{"https://b/", ""}};
  f.store.Tree("S") = {split};
  EXPECT_FALSE(f.actions.AddActiveTab(
      At(), {Tab(1, kDataPage, "", true), Tab(2, "https://b/")},
      {Split({1, 2})}));
  EXPECT_TRUE(f.store.calls.empty());
}

// Guard: the old store keeps the raw text; its row still matches.
TEST(BookmarkActionsTest, CtrlDFindsAPageTheStoreKeepsRaw) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", kDataPage)};
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, kDataPage, "", true)}));
  EXPECT_FALSE(f.actions.AddPageOnce(At(), kDataPage, "P"));
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, CtrlDNeedsAnActiveTabWithAUrl) {
  Fixture f;
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, "https://x/")}));
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {Tab(1, "", "", true)}));
  EXPECT_FALSE(f.actions.AddActiveTab(At(), {}));
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, CtrlDOnABoundTabStillBookmarksItsPage) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  // The page has left the saved URL: it is not bookmarked as it stands now.
  EXPECT_TRUE(
      f.actions.AddActiveTab(At(), {Tab(1, "https://moved/", "a", true)}));
  EXPECT_EQ(f.backend.CountCalls("tag"), 0);
}

// Mac toggleBookmark (SpaceSessionController+Actions.swift:290-306): Cmd+D
// on a pane stores the whole split, keyed by its first pane's URL.
TEST(BookmarkActionsTest, CtrlDInASplitStoresTheWholeSplitOnce) {
  Fixture f;
  const std::vector<TabItem> tabs = {Tab(1, "https://a/", "", false, "A"),
                                     Tab(2, "https://b/", "", true, "B")};
  EXPECT_TRUE(f.actions.AddActiveTab(At(), tabs, {Split({1, 2})}));
  EXPECT_FALSE(f.actions.AddActiveTab(At(), tabs, {Split({1, 2})}));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "split S [] https://a/ | A + https://b/ | B vertical"}));
}

// findSplitBookmark(byPrimaryURL:) (BookmarkModel.swift:782-787) looks only
// at bookmarks with a second pane, in the whole tree of the Space.
TEST(BookmarkActionsTest, CtrlDInASplitLooksForASplitBookmarkOnly) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  const std::vector<TabItem> tabs = {Tab(1, "https://a/", "", true),
                                     Tab(2, "https://b/")};
  EXPECT_TRUE(f.actions.AddActiveTab(At(), tabs, {Split({1, 2})}));
  // A split bookmark in a folder with that first URL, other panes: none.
  BookmarkNode split = Mark("s", "f", "https://c/");
  split.panes = {{"https://z/", ""}};
  f.store.Tree("T") = {Folder("f", ""), split};
  EXPECT_FALSE(f.actions.AddActiveTab(
      At(7, "T"), {Tab(1, "https://c/", "", true), Tab(2, "https://d/")},
      {Split({1, 2})}));
}

// No fallback to a single page when the split cannot be stored (:301).
TEST(BookmarkActionsTest, CtrlDInASplitWithAPaneWithoutAUrlStoresNothing) {
  Fixture f;
  EXPECT_FALSE(f.actions.AddActiveTab(
      At(), {Tab(1, "https://a/", "", true), Tab(2, "")}, {Split({1, 2})}));
  EXPECT_TRUE(f.store.calls.empty());
  // Mac's split branch needs the first pane's URL (:297-299); without it
  // the focused page is bookmarked alone.
  EXPECT_TRUE(f.actions.AddActiveTab(
      At(), {Tab(1, ""), Tab(2, "https://b/", "", true, "B")},
      {Split({1, 2})}));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"create S [] https://b/ | B"}));
}

TEST(BookmarkActionsTest, CtrlDOutsideASplitStoresThePageAsBefore) {
  Fixture f;
  EXPECT_TRUE(
      f.actions.AddActiveTab(At(),
                             {Tab(1, "https://a/"), Tab(2, "https://b/"),
                              Tab(3, "https://c/", "", true, "C")},
                             {Split({1, 2})}));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"create S [] https://c/ | C"}));
}

TEST(BookmarkActionsTest, ANewFolderOpensItsParentSoItsRowShows) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", "")};
  f.store.collapsed = {"S"};
  const std::string guid = f.actions.NewFolder(At(), "f", "Untitled");
  EXPECT_EQ(guid, "F1");
  EXPECT_TRUE(f.store.expanded.count("f"));
  EXPECT_FALSE(f.store.collapsed.count("S"));
}

TEST(BookmarkActionsTest, ANewFolderInAnotherSpacesFolderIsRefused) {
  Fixture f;
  f.store.Tree("T") = {Folder("g", "")};
  EXPECT_EQ(f.actions.NewFolder(At(), "g", "Untitled"), "");
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, AddToANewFolderMakesBothInOrder) {
  Fixture f;
  const std::string folder =
      f.actions.AddTabToNewFolder(At(), {Tab(1, "https://x/")}, 1, "Reading");
  EXPECT_EQ(folder, "F1");
  ASSERT_EQ(f.store.Tree("S").size(), 2u);
  EXPECT_EQ(f.store.Tree("S")[0].title, "Reading");
  EXPECT_EQ(f.store.Tree("S")[1].parent, "F1");
}

TEST(BookmarkActionsTest,
     AddToANewFolderLeavesNoEmptyFolderWhenTheBookmarkFails) {
  Fixture f;
  f.store.fail_bookmarks = true;
  EXPECT_EQ(f.actions.AddTabToNewFolder(At(), {Tab(1, "https://x/")}, 1, "N"),
            "");
  EXPECT_TRUE(f.store.Tree("S").empty());
}

TEST(BookmarkActionsTest, AddToANewFolderOfAnUnknownTabMakesNothing) {
  Fixture f;
  EXPECT_EQ(f.actions.AddTabToNewFolder(At(), {Tab(1, "https://x/")}, 5, "N"),
            "");
  EXPECT_TRUE(f.store.calls.empty());
}

// Mac createFolderAndBookmarkSplit (Tab+Sidebar.swift:643-662): a folder at
// the top level, then the split's bookmark in it.
TEST(BookmarkActionsTest, AddSplitToANewFolderMakesBothInOrder) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", "")};
  const std::vector<TabItem> tabs = {Tab(1, "https://a/", "", false, "A"),
                                     Tab(2, "https://b/", "", false, "B")};
  const std::string folder =
      f.actions.AddSplitToNewFolder(At(), tabs, Split({1, 2}), "Reading");
  EXPECT_EQ(folder, "F1");
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "folder S [] Reading",
                "split S [F1] https://a/ | A + https://b/ | B vertical"}));
}

TEST(BookmarkActionsTest, AddSplitToANewFolderLeavesNoEmptyFolder) {
  Fixture f;
  f.store.fail_bookmarks = true;
  const std::vector<TabItem> tabs = {Tab(1, "https://a/"),
                                     Tab(2, "https://b/")};
  EXPECT_EQ(f.actions.AddSplitToNewFolder(At(), tabs, Split({1, 2}), "N"), "");
  EXPECT_TRUE(f.store.Tree("S").empty());
  // A split that cannot be stored makes no folder at all.
  f.store.fail_bookmarks = false;
  f.store.calls.clear();
  EXPECT_EQ(f.actions.AddSplitToNewFolder(At(), {Tab(1, "https://a/")},
                                          Split({1, 2}), "N"),
            "");
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, RenameTrimsAndSkipsEmptyAndSame) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  EXPECT_TRUE(f.actions.Rename(At(), "a", "  New name \n"));
  EXPECT_EQ(f.store.Tree("S")[0].title, "New name");
  EXPECT_FALSE(f.actions.Rename(At(), "a", "   "));
  EXPECT_FALSE(f.actions.Rename(At(), "a", "New name"));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"rename a New name"}));
}

TEST(BookmarkActionsTest, RenameOfARowOfAnotherSpaceOrAFailingStoreIsFalse) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.store.Tree("T") = {Mark("b", "", "https://b/")};
  EXPECT_FALSE(f.actions.Rename(At(), "b", "x"));
  f.store.succeed = false;
  EXPECT_FALSE(f.actions.Rename(At(), "a", "x"));
  EXPECT_EQ(f.store.Tree("S")[0].title, "t-a");
}

TEST(BookmarkActionsTest, DeleteOfAnOpenBookmarkClosesItsPageOnly) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/"),
                       Mark("b", "", "https://b/")};
  f.actions.Delete(
      At(), {Tab(1, "https://a/", "a", true), Tab(2, "https://b/", "b")}, "a");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"delete a"}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 1 ", "close 7 1"}));
}

TEST(BookmarkActionsTest,
     DeleteOfAFolderClosesEveryPageInsideAndForgetsItsStates) {
  Fixture f;
  f.store.Tree("S") = {
      Folder("f", ""), Folder("g", "f"), Mark("a", "g", "https://a/"),
      Mark("b", "f", "https://b/"), Mark("c", "", "https://c/")};
  f.store.expanded = {"f", "g", "other"};
  f.actions.Delete(At(),
                   {Tab(1, "https://a/", "a"), Tab(2, "https://b/", "b"),
                    Tab(3, "https://c/", "c")},
                   "f");
  EXPECT_EQ(f.backend.CountCalls("close 7 1"), 1);
  EXPECT_EQ(f.backend.CountCalls("close 7 2"), 1);
  EXPECT_EQ(f.backend.CountCalls("close 7 3"), 0);
  EXPECT_EQ(f.store.Tree("S").size(), 1u);
  EXPECT_EQ(f.store.expanded, (std::set<std::string>{"other"}));
}

TEST(BookmarkActionsTest, DeleteThatTheStoreRefusesClosesNothing) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.store.succeed = false;
  f.actions.Delete(At(), {Tab(1, "https://a/", "a")}, "a");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, DeleteOfAnUnknownRowOrOneOfAnotherSpaceDoesNothing) {
  Fixture f;
  f.store.Tree("T") = {Mark("b", "", "https://b/")};
  f.actions.Delete(At(), {Tab(1, "https://b/", "b")}, "b");
  f.actions.Delete(At(), {}, "nope");
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, OnlyAFolderWithSomethingInItAsksBeforeDeleting) {
  Fixture f;
  f.store.Tree("S") = {Folder("empty", ""), Folder("full", ""),
                       Mark("a", "full", "https://a/"),
                       Mark("b", "", "https://b/")};
  EXPECT_FALSE(f.actions.NeedsConfirmation(At(), "empty"));
  EXPECT_TRUE(f.actions.NeedsConfirmation(At(), "full"));
  EXPECT_FALSE(f.actions.NeedsConfirmation(At(), "b"));
  EXPECT_FALSE(f.actions.NeedsConfirmation(At(), "nope"));
}

TEST(BookmarkActionsTest, ReplaceSavedUrlWritesThePagesUrlOnlyWhenItDiffers) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.actions.ReplaceSavedUrl(At(), {Tab(1, "https://a/", "a")}, "a");
  EXPECT_TRUE(f.store.calls.empty());
  f.actions.ReplaceSavedUrl(At(), {Tab(1, "https://a/next", "a")}, "a");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"url a https://a/next"}));
  // Not open in this Browser: nothing to take the URL from.
  f.store.calls.clear();
  f.actions.ReplaceSavedUrl(At(), {Tab(1, "https://q/")}, "a");
  EXPECT_TRUE(f.store.calls.empty());
}

// The editor's folder choice is the Space's folders,
// depth first, each level in its stored order, depth 1 at the top level
// (Mac EditPinnedTabView.swift:985-999, :1042-1047).
TEST(BookmarkActionsTest, TheFolderListIsTheSpacesFoldersDepthFirst) {
  Fixture f;
  f.store.Tree("S") = {
      Folder("r", ""),  Mark("a", "r", "https://a/"), Folder("d", "r"),
      Folder("e", "d"), Mark("b", "", "https://b/"),  Folder("w", "")};
  f.store.Tree("T") = {Folder("x", "")};
  const std::vector<BookmarkActions::FolderEntry> list =
      f.actions.FolderList(At());
  ASSERT_EQ(list.size(), 4u);
  EXPECT_EQ(list[0], (BookmarkActions::FolderEntry{"r", "f-r", 1}));
  EXPECT_EQ(list[1], (BookmarkActions::FolderEntry{"d", "f-d", 2}));
  EXPECT_EQ(list[2], (BookmarkActions::FolderEntry{"e", "f-e", 3}));
  EXPECT_EQ(list[3], (BookmarkActions::FolderEntry{"w", "f-w", 1}));
  EXPECT_TRUE(f.actions.FolderList(At(7, "U")).empty());
}

// The editor's Save (Mac BookmarkModel+Sidebar.swift:500-528,
// BookmarkModel.swift:543-613): name and address in one write, then a move
// to the end of the chosen folder only when it changed.
TEST(BookmarkActionsTest, EditWritesNameAndAddressAndMovesOnlyToAnotherFolder) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Folder("g", ""),
                       Mark("a", "f", "https://a/")};
  EXPECT_TRUE(
      f.actions.Edit(At(), {}, "a", "Mail", "127.0.0.1:8000/m", "f", "f"));
  EXPECT_EQ(
      f.store.calls,
      (std::vector<std::string>{"update a Mail | https://127.0.0.1:8000/m"}));
  f.store.calls.clear();
  EXPECT_TRUE(f.actions.Edit(At(), {}, "a", "Mail", "https://m/", "g", "f"));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                               "update a Mail | https://m/", "move a [g]"}));
  f.store.calls.clear();
  // The root entry takes it out of every folder.
  EXPECT_TRUE(f.actions.Edit(At(), {}, "a", "Mail", "https://m/", "", "g"));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                               "update a Mail | https://m/", "move a []"}));
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, EditStoresAPhiPageInTheFrameworksForm) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  EXPECT_TRUE(f.actions.Edit(At(), {}, "a", "V", "phi://version/", "", ""));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"update a V | chrome://version/"}));
}

// Unlike a pinned tab, the bound tab loads only a changed address
// (BookmarkModel.swift:597-613).
TEST(BookmarkActionsTest, EditLoadsTheBoundTabOnlyWhenTheAddressChanged) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  const std::vector<TabItem> tabs = {Tab(5, "https://a/away", "a"),
                                     Tab(6, "https://n/")};
  EXPECT_TRUE(
      f.actions.Edit(At(), tabs, "a", "Only the name", "https://a/", "", ""));
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_TRUE(f.actions.Edit(At(), tabs, "a", "N", "https://n/", "", ""));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://n/"}));
}

// Mac: the update's failure is only logged and the move is its own write
// (LocalStore+Bookmark.swift:1310-1324, :814-830).
TEST(BookmarkActionsTest, EditWithAnAddressThatIsNoUrlStillMovesTheBookmark) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& text) { problems.push_back(text); });
  f.store.Tree("S") = {Folder("f", ""), Folder("g", ""),
                       Mark("a", "f", "https://a/")};
  EXPECT_FALSE(f.actions.Edit(At(), {Tab(5, "https://a/", "a")}, "a", "Mail",
                              "not a url", "g", "f"));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"move a [g]"}));
  const BookmarkNode& node = f.store.Tree("S").back();
  EXPECT_EQ(node.guid, "a");
  EXPECT_EQ(node.title, "t-a");
  EXPECT_EQ(node.url, "https://a/");
  EXPECT_EQ(node.parent, "g");
  EXPECT_TRUE(f.backend.calls.empty());
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_EQ(problems[0].find("not a url"), std::string::npos);
}

TEST(BookmarkActionsTest, EditThatTheStoreRefusesStillMovesAndLoadsNothing) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& text) { problems.push_back(text); });
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "", "https://a/")};
  f.store.fail_update = true;
  EXPECT_FALSE(f.actions.Edit(At(), {Tab(5, "https://a/", "a")}, "a", "Mail",
                              "https://m/", "f", ""));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                               "update a Mail | https://m/", "move a [f]"}));
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_EQ(problems.size(), 1u);
}

// The first write stays when the move is refused: the bookmark keeps its new
// name and address in its old folder, and the bound tab still loads.
TEST(BookmarkActionsTest, AMoveTheStoreRefusesKeepsTheNewNameAndAddress) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& text) { problems.push_back(text); });
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "", "https://a/")};
  f.store.fail_move = true;
  EXPECT_FALSE(f.actions.Edit(At(), {Tab(5, "https://a/", "a")}, "a", "Mail",
                              "https://m/", "f", ""));
  const BookmarkNode& node = f.store.Tree("S").back();
  EXPECT_EQ(node.title, "Mail");
  EXPECT_EQ(node.url, "https://m/");
  EXPECT_EQ(node.parent, "");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://m/"}));
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_EQ(problems[0].find("https://m/"), std::string::npos);
}

// Mac compares the choice with the folder the bookmark was in when the
// editor opened (BookmarkModel+Sidebar.swift:476, :516-517): moved
// elsewhere meanwhile, an unchanged choice moves nothing, a changed one
// moves it even when it is already there.
TEST(BookmarkActionsTest, EditComparesTheChoiceWithTheFolderAtOpen) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Folder("g", ""),
                       Mark("a", "g", "https://a/")};
  EXPECT_TRUE(f.actions.Edit(At(), {}, "a", "A", "https://a/", "f", "f"));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"update a A | https://a/"}));
  f.store.calls.clear();
  EXPECT_TRUE(f.actions.Edit(At(), {}, "a", "A", "https://a/", "g", "f"));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"update a A | https://a/",
                                                     "move a [g]"}));
}

// Gone while the editor was open (another Phi window deleted it), or a
// folder: nothing is written.
TEST(BookmarkActionsTest, EditOfABookmarkThatIsGoneOrAFolderWritesNothing) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", "")};
  f.store.Tree("T") = {Mark("a", "", "https://a/")};
  EXPECT_FALSE(f.actions.Edit(At(), {}, "a", "Mail", "https://m/", "f", ""));
  EXPECT_FALSE(f.actions.Edit(At(), {}, "f", "Mail", "https://m/", "", ""));
  EXPECT_TRUE(f.store.calls.empty());
}

// The editor's "New Folder..." page: Save makes the folder
// at the top level of THIS Space, not inside the folder that was selected
// (Mac BookmarkModel+Sidebar.swift:490-496), then saves the whole edit with
// that folder as the choice (EditPinnedTabView.swift:932-941).
TEST(BookmarkActionsTest, EditIntoANewFolderMakesItAtTheTopAndMovesIntoIt) {
  Fixture f;
  f.store.Tree("S") = {Folder("g", ""), Mark("a", "g", "https://a/")};
  const std::vector<TabItem> tabs = {Tab(5, "https://a/", "a")};
  EXPECT_TRUE(f.actions.EditIntoNewFolder(At(), tabs, "a", "Mail", "https://m/",
                                          "Later", "g"));
  const std::vector<std::string> writes = f.store.calls;
  ASSERT_GE(writes.size(), 3u);
  EXPECT_EQ(writes[0], "folder S [] Later");
  EXPECT_EQ(writes[1], "update a Mail | https://m/");
  EXPECT_EQ(writes[2], "move a [F1]");
  const BookmarkNode* node = nullptr;
  for (const BookmarkNode& n : f.store.Tree("S")) {
    if (n.guid == "a") {
      node = &n;
    }
  }
  ASSERT_NE(node, nullptr);
  EXPECT_EQ(node->parent, "F1");
  EXPECT_EQ(node->title, "Mail");
  // The bound tab loads the new address as an edit of it would.
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://m/"}));
  // The name is trimmed.
  Fixture g;
  g.store.Tree("S") = {Mark("a", "", "https://a/")};
  EXPECT_TRUE(g.actions.EditIntoNewFolder(At(), {}, "a", "A", "https://a/",
                                          "  Later \n", ""));
  ASSERT_FALSE(g.store.calls.empty());
  EXPECT_EQ(g.store.calls.front(), "folder S [] Later");
}

// As the editor and Mac's two independent writes: an address that is no
// URL writes no name and no address, the folder is made and the bookmark
// moves into it.
TEST(BookmarkActionsTest, EditIntoANewFolderWithAnAddressThatIsNoUrl) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& text) { problems.push_back(text); });
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  EXPECT_FALSE(f.actions.EditIntoNewFolder(At(), {Tab(5, "https://a/", "a")},
                                           "a", "Mail", "not a url", "Later",
                                           ""));
  ASSERT_FALSE(f.store.calls.empty());
  EXPECT_EQ(f.store.calls.front(), "folder S [] Later");
  EXPECT_EQ(f.store.calls.back(), "move a [F1]");
  for (const std::string& call : f.store.calls) {
    EXPECT_EQ(call.find("update"), std::string::npos) << call;
  }
  const BookmarkNode& node = f.store.Tree("S").back();
  EXPECT_EQ(node.title, "t-a");
  EXPECT_EQ(node.url, "https://a/");
  EXPECT_EQ(node.parent, "F1");
  EXPECT_TRUE(f.backend.calls.empty());
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_EQ(problems[0].find("Later"), std::string::npos);
  EXPECT_EQ(problems[0].find("not a url"), std::string::npos);
}

// A folder the store refuses: nothing of the edit is written, one line that
// names neither the folder nor the address.
TEST(BookmarkActionsTest, EditIntoANewFolderThatTheStoreRefusesWritesNothing) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& text) { problems.push_back(text); });
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.store.succeed = false;
  EXPECT_FALSE(f.actions.EditIntoNewFolder(At(), {Tab(5, "https://a/", "a")},
                                           "a", "Mail", "https://m/", "Later",
                                           ""));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"folder S [] Later"}));
  EXPECT_TRUE(f.backend.calls.empty());
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_EQ(problems[0].find("Later"), std::string::npos);
  EXPECT_EQ(problems[0].find("https://m/"), std::string::npos);
}

// Gone while the editor was open, a folder row, or a name that is blank:
// nothing is written, and no empty folder is left behind.
TEST(BookmarkActionsTest, EditIntoANewFolderOfNothingWritesNothing) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", "")};
  f.store.Tree("T") = {Mark("a", "", "https://a/")};
  EXPECT_FALSE(
      f.actions.EditIntoNewFolder(At(), {}, "a", "M", "https://m/", "L", ""));
  EXPECT_FALSE(
      f.actions.EditIntoNewFolder(At(), {}, "f", "M", "https://m/", "L", ""));
  f.store.Tree("S").push_back(Mark("b", "", "https://b/"));
  EXPECT_FALSE(
      f.actions.EditIntoNewFolder(At(), {}, "b", "M", "https://m/", " \t", ""));
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, OpenInNewTabOpensTheSavedUrlUnbound) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.actions.OpenInNewTab(At(), "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"open 7 https://a/"}));
}

TEST(BookmarkActionsTest, TheBookmarksOfASpaceAreTheMarksItClaims) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://a/")};
  f.store.Tree("T") = {Mark("b", "", "https://b/")};
  EXPECT_EQ(f.actions.Bookmarks(At()), (std::set<std::string>{"a"}));
}

TEST(BookmarkActionsTest, AClosedRowShowsTheIconTheStoreKeeps) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  const BookmarkView view = f.actions.View(At(), {}, "Space S");
  ASSERT_EQ(view.section.rows.size(), 1u);
  EXPECT_NE(view.section.rows[0].stored, 0u);
  EXPECT_NE(f.pinned.IconOf("a"), nullptr);
}

// Mac BookmarkCellView.swift:830-865: a split bookmark's row keeps the first
// pane's icon; each other pane's is the profile's favicon of its URL. Here
// the history's by URL, kept under "<guid>~<slot>" (no record has that guid).
TEST(BookmarkActionsTest, ASplitRowGetsEachPanesIconByItsUrl) {
  Fixture f;
  BookmarkNode split = Mark("s", "", "https://a/");
  split.panes = {{"https://b/", ""}, {"https://c/", "C"}, {"https://d/", ""}};
  f.store.Tree("S") = {split, Mark("m", "", "https://m/")};
  f.backend.url_favicons["https://b/"] = SolidFavicon(16, 16, 5);
  f.backend.url_favicons["https://d/"] = SolidFavicon(16, 16, 6);
  const BookmarkView view = f.actions.View(At(), {}, "Space S");
  ASSERT_EQ(view.section.rows.size(), 2u);
  const BookmarkRow& row = view.section.rows[0];
  ASSERT_EQ(row.pane_stored.size(), 3u);
  EXPECT_NE(row.pane_stored[0], 0u);
  EXPECT_EQ(row.pane_stored[1], 0u);
  EXPECT_NE(row.pane_stored[2], 0u);
  EXPECT_NE(f.pinned.IconOf("s~1"), nullptr);
  EXPECT_EQ(f.pinned.IconOf("s~2"), nullptr);
  EXPECT_NE(f.pinned.IconOf("s~3"), nullptr);
  EXPECT_TRUE(view.section.rows[1].pane_stored.empty());
}

// Mac BookmarkCellView.swift:781: a closed bookmark's stored icon is
// compared with the favicon database's and replaced. A split's other panes
// have no record to write to and are not asked for.
TEST(BookmarkActionsTest, AClosedRowsStoredIconIsRefreshed) {
  Fixture f;
  BookmarkNode split = Mark("s", "", "https://a/");
  split.panes = {{"https://b/", ""}};
  f.store.Tree("S") = {split};
  f.pins.favicons["s"] = SolidFavicon(16, 16, 9);
  f.actions.View(At(), {}, "Space S");
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);
  EXPECT_EQ(f.backend.CountCalls("dbfav 7 https://a/"), 1);
  EXPECT_TRUE(f.pinned.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(f.pins.favicons["s"].bgra, SolidFavicon(32, 32, 50).bgra);
}

TEST(BookmarkActionsTest, AnOpenRowsStoredIconIsNotAskedFor) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  f.actions.View(At(), {Tab(1, "https://a/", "a")}, "S");
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 0);
}

TEST(BookmarkActionsTest, AnOpenRowWithItsOwnFaviconNeedsNoStoredIcon) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  TabItem tab = Tab(1, "https://a/", "a");
  tab.favicon = 5;
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  const BookmarkView view = f.actions.View(At(), {tab}, "S");
  EXPECT_EQ(view.section.rows[0].favicon, 5u);
  EXPECT_EQ(view.section.rows[0].stored, 0u);
}

// What the controller does after each send: the open bookmarks' live icons.
void KeepLiveIcons(Fixture& f, const std::vector<TabItem>& tabs) {
  const BookmarkView view = f.actions.View(At(), tabs, "S");
  f.pinned.SaveFavicons(At(), PinnedView(), BookmarkActions::LiveIcons(view));
}

TEST(BookmarkActionsTest,
     AnOpenBookmarkKeepsTheIconOfItsPageWhileOnTheSavedUrl) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  TabItem tab = Tab(1, "https://a/", "a");
  tab.favicon = 5;
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  KeepLiveIcons(f, {tab});
  ASSERT_TRUE(f.pins.favicons.count("a"));
  EXPECT_EQ(f.pins.favicons["a"].bgra, SolidFavicon(16, 16, 3).bgra);
}

TEST(BookmarkActionsTest, AnIconSeenWhileTheBookmarkPageIsElsewhereIsNotKept) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  TabItem tab = Tab(1, "https://elsewhere/", "a");
  tab.favicon = 5;
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  KeepLiveIcons(f, {tab});
  EXPECT_FALSE(f.pins.favicons.count("a"));
}

TEST(BookmarkActionsTest, ReplacingTheSavedUrlKeepsTheIconThePageAlreadyHas) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);  // The old site's icon.
  TabItem tab = Tab(1, "https://b/", "a");
  tab.favicon = 5;  // Its own icon arrived while the page was elsewhere.
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  KeepLiveIcons(f, {tab});
  EXPECT_EQ(f.pins.favicons["a"].bgra, SolidFavicon(16, 16, 9).bgra);
  f.actions.ReplaceSavedUrl(At(), {tab}, "a");
  KeepLiveIcons(f, {tab});  // The same revision, now on the saved URL.
  EXPECT_EQ(f.pins.favicons["a"].bgra, SolidFavicon(16, 16, 3).bgra);
}

TEST(BookmarkActionsTest, ABookmarkHiddenByAFoldedFolderKeepsItsIconToo) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""), Mark("a", "f", "https://a/")};
  TabItem tab = Tab(1, "https://a/", "a");
  tab.favicon = 5;
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  KeepLiveIcons(f, {tab});  // Folder f is folded: the row is not listed.
  EXPECT_TRUE(f.pins.favicons.count("a"));
}

TEST(BookmarkActionsTest, TheIconOfADeletedRowIsNotKept) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/"),
                       Mark("b", "", "https://b/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  f.actions.View(At(), {}, "S");
  EXPECT_EQ(f.pinned.KeptIcons(), 2u);
  f.store.Tree("S").erase(f.store.Tree("S").begin());
  f.actions.View(At(), {}, "S");
  EXPECT_EQ(f.pinned.IconOf("a"), nullptr);
  EXPECT_EQ(f.pinned.KeptIcons(), 1u);
}

TEST(BookmarkActionsTest, TheIconsOfOneSpaceSurviveTheViewOfAnother) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.store.Tree("T") = {Mark("b", "", "https://b/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  f.pins.favicons["b"] = SolidFavicon(16, 16, 4);
  f.actions.View(At(7, "S"), {}, "S");
  f.actions.View(At(8, "T"), {}, "T");
  EXPECT_NE(f.pinned.IconOf("a"), nullptr);
  EXPECT_NE(f.pinned.IconOf("b"), nullptr);
  EXPECT_EQ(f.pinned.KeptIcons(), 2u);
}

TEST(BookmarkActionsTest, BookmarkAndPinnedIconsDoNotPruneEachOther) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.pins.favicons["a"] = SolidFavicon(16, 16, 9);
  f.pins.records = {PinRecord{"p", "https://p/", "", "", {}, ""}};
  f.pins.favicons["p"] = SolidFavicon(16, 16, 4);
  f.actions.View(At(), {}, "S");
  f.pinned.View(At(), {});
  f.actions.View(At(), {}, "S");
  EXPECT_NE(f.pinned.IconOf("a"), nullptr);
  EXPECT_NE(f.pinned.IconOf("p"), nullptr);
}

TEST(BookmarkActionsTest, ReplaceIsEnabledOnlyForAnOpenRowAwayFromItsSavedUrl) {
  BookmarkRow row;
  row.node.url = "https://a/";
  EXPECT_FALSE(BookmarkActions::CanReplaceSavedUrl(row));  // Not open.
  row.tab = 3;
  row.tab_url = "https://a/";
  EXPECT_FALSE(BookmarkActions::CanReplaceSavedUrl(row));
  row.tab_url = "https://a/b";
  EXPECT_TRUE(BookmarkActions::CanReplaceSavedUrl(row));
  row.tab_url = "";
  EXPECT_FALSE(BookmarkActions::CanReplaceSavedUrl(row));
}

// Mac replacementPageForBookmark (BrowserState+Bookmark.swift:
// 519-531) normalizes the tab's address before comparing: the saved page
// in its stored form is not "another page".
TEST(BookmarkActionsTest, ReplaceIsNotOfferedForThePageInItsStoredForm) {
  BookmarkRow row;
  row.node.url = kDataPageStored;
  row.tab = 3;
  row.tab_url = kDataPage;
  EXPECT_FALSE(BookmarkActions::CanReplaceSavedUrl(row));
  row.tab_url = "data:text/html,<h1>other</h1>";
  EXPECT_TRUE(BookmarkActions::CanReplaceSavedUrl(row));
}

TEST(BookmarkActionsTest, WithoutAStoreEverythingIsQuiet) {
  FakeTabBackend backend;
  FakePinStore pins;
  PinnedActions pinned(&backend, &pins);
  BookmarkActions actions(&backend, nullptr, &pinned);
  actions.Click(At(), {}, "a");
  EXPECT_EQ(actions.AddTab(At(), {Tab(1, "https://x/")}, 1, ""), "");
  EXPECT_FALSE(actions.AddActiveTab(At(), {Tab(1, "https://x/", "", true)}));
  EXPECT_FALSE(actions.View(At(), {}, "S").section.shown);
  EXPECT_TRUE(backend.calls.empty());
}

// --- Split bookmarks open as their split -----------------------------------

// A split bookmark of `urls` (two to four) with the saved `layout`.
BookmarkNode SplitMark(const char* guid,
                       std::vector<std::string> urls,
                       const char* layout = "") {
  BookmarkNode n = Mark(guid, "", "");
  n.url = urls[0];
  for (size_t i = 1; i < urls.size(); ++i) {
    n.panes.push_back({urls[i], ""});
  }
  n.layout = layout;
  return n;
}

// Mac openBookmark (BrowserState+Bookmark.swift:254-258) and openURLsAsSplit
// (BrowserState+Split.swift:2380-2397): the saved addresses open as a new
// split in the saved order, as Duplicate Split opens one.
TEST(BookmarkActionsTest, ClickOnAClosedSplitBookmarkOpensItsSplitOfTwo) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://a/", "open 7 https://b/",
                                      "split 7 9001 9000"}));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"seen a"}));
}

// Three and four panes keep the saved slot order; a stacked layout is laid
// out stacked (Mac bookmark.layout, BrowserState+Bookmark.swift:256-258).
TEST(BookmarkActionsTest,
     ClickOnASplitBookmarkOfThreeAndFourKeepsOrderAndLayout) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/", "https://c/"}, "horizontal"),
      SplitMark("d", {"https://d/", "https://e/", "https://f/", "https://g/"},
                "vertical")};
  f.actions.Click(At(), {}, "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{
                                 "open 7 https://a/", "open 7 https://b/",
                                 "split 7 9001 9000", "layout 7 s1 horizontal",
                                 "open 7 https://c/", "join 7 s1 9002 2"}));
  f.backend.calls.clear();
  f.actions.Click(At(), {}, "d");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://d/", "open 7 https://e/",
                                      "split 7 9004 9003", "open 7 https://f/",
                                      "join 7 s2 9005 2", "open 7 https://g/",
                                      "join 7 s2 9006 3"}));
}

// The tabs of a split `id` the framework reports for the panes `ids`.
std::vector<TabItem> Panes(const char* id,
                           const std::vector<int32_t>& ids,
                           int32_t active = 0) {
  std::vector<TabItem> tabs;
  tabs.reserve(ids.size());
  for (int32_t pane : ids) {
    TabItem t = Tab(pane, ("https://p" + std::to_string(pane) + "/").c_str(),
                    "", pane == active);
    t.split_id = id;
    tabs.push_back(t);
  }
  return tabs;
}

std::vector<TabItem> Plus(std::vector<TabItem> a,
                          const std::vector<TabItem>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

std::vector<int32_t> Ids(const std::vector<TabItem>& tabs) {
  std::vector<int32_t> ids;
  ids.reserve(tabs.size());
  for (const TabItem& tab : tabs) {
    ids.push_back(tab.id);
  }
  return ids;
}

// Mac registers the binding when the split is made (BrowserState+Split.swift:
// 2253-2263): the row reads open and stands for the split, whose panes leave
// the normal list (BrowserState.swift:1352-1365); the row's icon follows the
// first pane (BrowserState+Bookmark.swift:393-397).
TEST(BookmarkActionsTest, TheOpenedSplitIsBoundAndItsRowStandsForIt) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a");
  // The framework's next report: the split s1 of the two new tabs, the second
  // one active.
  const std::vector<TabItem> tabs =
      Plus({Tab(1, "https://x/")}, Panes("s1", {9000, 9001}, 9001));
  const BookmarkView view = f.actions.View(At(), tabs, "S");
  ASSERT_EQ(view.section.rows.size(), 1u);
  EXPECT_EQ(view.section.rows[0].tab, 9000);
  EXPECT_TRUE(view.section.rows[0].active);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{1}));
}

// Mac: a second press brings the bound split back, its first pane active and
// focused, and opens nothing (BrowserState+Bookmark.swift:246-253).
TEST(BookmarkActionsTest, ASecondPressActivatesTheFirstPaneAndOpensNothing) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs =
      Plus(Panes("s1", {9000, 9001}), {Tab(1, "https://x/", "", true)});
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  f.actions.Click(At(), tabs, "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"activate 7 9000"}));
}

// Active only while the active tab is one of the split's panes
// (BrowserState+Bookmark.swift:400-406).
TEST(BookmarkActionsTest, TheBoundRowIsActiveOnlyWhileOneOfItsPanesIs) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const BookmarkView other = f.actions.View(
      At(), Plus(Panes("s1", {9000, 9001}), {Tab(1, "https://x/", "", true)}),
      "S");
  EXPECT_EQ(other.section.rows[0].tab, 9000);
  EXPECT_FALSE(other.section.rows[0].active);
  const BookmarkView first =
      f.actions.View(At(), Panes("s1", {9000, 9001}, 9000), "S");
  EXPECT_TRUE(first.section.rows[0].active);
}

// Mac handleSplitRemoved (BrowserState+Split.swift:794-829): the split gone
// (two panes and one closed, or all closed), the binding ends, what is left
// is listed again, and a press opens the split anew.
TEST(BookmarkActionsTest, TheBindingEndsWhenItsSplitIsGone) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  f.actions.View(At(), Panes("s1", {9000, 9001}, 9001), "S");
  // One pane closed: the framework dissolved the split; the other is a tab.
  const std::vector<TabItem> left = {Tab(9000, "https://a/", "", true)};
  const BookmarkView view = f.actions.View(At(), left, "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9000}));
  // The old split's id coming back later (a reopened split) is not bound.
  const BookmarkView back =
      f.actions.View(At(), Panes("s1", {9000, 9005}), "S");
  EXPECT_EQ(back.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(back.normal), (std::vector<int32_t>{9000, 9005}));
  f.backend.calls.clear();
  f.actions.Click(At(), left, "a");
  EXPECT_EQ(f.backend.calls.front(), "open 7 https://a/");
}

// The framework tells of the new split after the press (it batches its tab
// changes): a report that has not caught up keeps the binding.
TEST(BookmarkActionsTest, AReportFromBeforeTheSplitShowsKeepsTheBinding) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a");
  const BookmarkView stale =
      f.actions.View(At(), {Tab(1, "https://x/", "", true)}, "S");
  EXPECT_EQ(stale.section.rows[0].tab, 0);
  const BookmarkView now = f.actions.View(
      At(), Plus({Tab(1, "https://x/")}, Panes("s1", {9000, 9001}, 9001)), "S");
  EXPECT_EQ(now.section.rows[0].tab, 9000);
  EXPECT_EQ(Ids(now.normal), (std::vector<int32_t>{1}));
}

// A split of three that loses a pane stays up under its id (the framework,
// tab_strip_model.cc RemoveTabFromSplit) and stays bound (Mac
// handleSplitContentsChanged, BrowserState+Split.swift:690-725).
TEST(BookmarkActionsTest, ASplitOfThreeThatLosesAPaneStaysBound) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/", "https://c/"})};
  f.actions.Click(At(), {}, "a");
  f.actions.View(At(), Panes("s1", {9000, 9001, 9002}, 9002), "S");
  const BookmarkView view =
      f.actions.View(At(), Panes("s1", {9000, 9001}, 9001), "S");
  EXPECT_EQ(view.section.rows[0].tab, 9000);
  EXPECT_TRUE(view.normal.empty());
}

// No timer and no pending record (Linux; Mac's 5 s cleanup, BrowserState+
// Split.swift:2417-2425): a step that fails binds nothing, and the tabs it
// opened stay as ordinary tabs in the normal list.
TEST(BookmarkActionsTest, AFailedStepBindsNothingAndLeavesTheTabsListed) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/", "https://c/"})};
  // The third pane does not join: the framework has a split of two and a tab.
  f.backend.joins_succeed = false;
  f.actions.Click(At(), {}, "a");
  EXPECT_EQ(f.backend.calls.back(), "join 7 s1 9002 2");
  std::vector<TabItem> tabs =
      Plus(Panes("s1", {9000, 9001}), {Tab(9002, "https://c/", "", true)});
  BookmarkView view = f.actions.View(At(), tabs, "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9000, 9001, 9002}));
  // The second tab does not open: the first stays a tab, nothing is split.
  Fixture g;
  g.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  g.backend.on_call = [&g](const std::string& call) {
    if (call == "open 7 https://b/") {
      g.backend.actions_succeed = false;
    }
  };
  g.actions.Click(At(), {}, "a");
  EXPECT_EQ(g.backend.calls, (std::vector<std::string>{"open 7 https://a/",
                                                       "open 7 https://b/"}));
  g.backend.actions_succeed = true;
  view = g.actions.View(At(), {Tab(9000, "https://a/", "", true)}, "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9000}));
}

// Mac keeps one map per window (TabDraggingSession.swift:491-497): the same
// bookmark pressed in two Browsers binds one split in each.
TEST(BookmarkActionsTest, EachBrowserBindsItsOwnSplit) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(7), {}, "a");
  f.actions.View(At(7), Panes("s1", {9000, 9001}), "S");
  // Browser 8 has no split bound: the press opens one there.
  f.backend.calls.clear();
  f.actions.Click(At(8), {Tab(1, "https://x/", "", true)}, "a");
  EXPECT_EQ(f.backend.calls.front(), "open 8 https://a/");
  const BookmarkView eight = f.actions.View(
      At(8), Plus({Tab(1, "https://x/")}, Panes("s2", {9002, 9003}, 9003)),
      "S");
  EXPECT_EQ(eight.section.rows[0].tab, 9002);
  // Browser 7 still has its own.
  EXPECT_EQ(
      f.actions.View(At(7), Panes("s1", {9000, 9001}), "S").section.rows[0].tab,
      9000);
  // A split with Browser 7's id in Browser 8 is not bound there.
  EXPECT_EQ(Ids(f.actions.View(At(8), Panes("s1", {5, 6}), "S").normal),
            (std::vector<int32_t>{5, 6}));
}

// A split the account has no binding for (here: another store) is an
// ordinary split after a restart: the row reads closed and no tab is hidden
// (BrowserState+Bookmark.swift:584-588).
TEST(BookmarkActionsTest, AfterARestartTheSplitIsOrdinaryAndNoTabIsHidden) {
  FakeBookmarkStore store;
  store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  {
    Fixture f;
    f.store.Tree("S") = store.Tree("S");
    f.actions.Click(At(), {}, "a");
    EXPECT_EQ(f.actions.View(At(), Panes("s1", {9000, 9001}), "S")
                  .section.rows[0]
                  .tab,
              9000);
  }
  // The next run: session restore brought the split back.
  Fixture next;
  next.store.Tree("S") = store.Tree("S");
  const BookmarkView view =
      next.actions.View(At(), Panes("s9", {41, 42}, 42), "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{41, 42}));
}

// Mac closeBookmark (BrowserState+Bookmark.swift:409-424), the row's minus and
// its menu's Close Tab (BookmarkModel+Sidebar.swift:199-208): every pane of
// the bound split closes. A single bookmark closes its tab as before.
TEST(BookmarkActionsTest, CloseClosesEveryPaneOfTheBoundSplit) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/", "https://c/"}),
      Mark("m", "", "https://m/")};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs =
      Plus(Panes("s1", {9000, 9001, 9002}), {Tab(5, "https://m/", "m", true)});
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  f.actions.Close(At(), tabs, "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 9000", "close 7 9001",
                                      "close 7 9002"}));
  f.backend.calls.clear();
  f.actions.Close(At(), tabs, "m");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"close 7 5"}));
  // A closed bookmark: nothing.
  f.backend.calls.clear();
  f.actions.Close(At(), {Tab(1, "https://x/")}, "a");
  EXPECT_TRUE(f.backend.calls.empty());
}

// Mac closeOpenTabsForRemovedBookmark (BrowserState.swift:9620-9662): deleting
// a split bookmark ends its binding and closes the bound split's panes.
TEST(BookmarkActionsTest, DeleteClosesTheBoundSplitsPanes) {
  Fixture f;
  f.store.Tree("S") = {Folder("f", ""),
                       SplitMark("a", {"https://a/", "https://b/"})};
  f.store.Tree("S")[1].parent = "f";
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs =
      Plus(Panes("s1", {9000, 9001}), {Tab(1, "https://x/", "", true)});
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  f.actions.Delete(At(), tabs, "f");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 9000", "close 7 9001"}));
}

// A split bookmark's Open in New Tab (Mac openSplitInNewTab, BookmarkModel+
// Sidebar.swift:339-346): every saved pane, in the saved layout, no binding.
TEST(BookmarkActionsTest, OpenSplitInNewTabOpensAnUnboundSplitOfEveryPane) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/", "https://c/", "https://d/"},
                "horizontal")};
  f.actions.OpenSplitInNewTab(At(), "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{
                "open 7 https://a/", "open 7 https://b/", "split 7 9001 9000",
                "layout 7 s1 horizontal", "open 7 https://c/",
                "join 7 s1 9002 2", "open 7 https://d/", "join 7 s1 9003 3"}));
  // Bound to nothing: the panes are ordinary tabs of the normal list and the
  // row reads closed.
  const BookmarkView view =
      f.actions.View(At(), Panes("s1", {9000, 9001, 9002, 9003}), "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9000, 9001, 9002, 9003}));
  // The press does not stamp the bookmark as seen (only openBookmark does).
  EXPECT_TRUE(f.store.calls.empty());
}

TEST(BookmarkActionsTest, OpenSplitInNewTabLeavesABoundSplitBound) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> bound = Panes("s1", {9000, 9001}, 9000);
  f.actions.View(At(), bound, "S");
  f.backend.calls.clear();
  f.actions.OpenSplitInNewTab(At(), "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://a/", "open 7 https://b/",
                                      "split 7 9003 9002"}));
  const BookmarkView view =
      f.actions.View(At(), Plus(bound, Panes("s2", {9002, 9003})), "S");
  EXPECT_EQ(view.section.rows[0].tab, 9000);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9002, 9003}));
}

TEST(BookmarkActionsTest, OpenSplitInNewTabOfAPlainBookmarkOpensNothing) {
  Fixture f;
  f.store.Tree("S") = {Mark("a", "", "https://a/")};
  f.actions.OpenSplitInNewTab(At(), "a");
  EXPECT_TRUE(f.backend.calls.empty());
}

// Mac convertSplitLayout (BookmarkModel+Sidebar.swift:350-357): the other
// layout is stored; with a split bound to the bookmark, that split takes it
// (BrowserState+Bookmark.swift:296-302).
TEST(BookmarkActionsTest, ConvertStoresTheOtherLayoutAndKeepsPanesAndNames) {
  Fixture f;
  BookmarkNode split = SplitMark("a", {"https://a/", "https://b/"}, "vertical");
  split.panes[0].title = "B";
  f.store.Tree("S") = {split};
  f.actions.ConvertSplitLayout(At(), {}, "a");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"layout a horizontal"}));
  EXPECT_EQ(f.store.Tree("S")[0].layout, "horizontal");
  EXPECT_EQ(f.store.Tree("S")[0].panes, split.panes);
  EXPECT_EQ(f.store.Tree("S")[0].title, split.title);
  EXPECT_TRUE(f.backend.calls.empty());
  // Twice is back to the first layout.
  f.actions.ConvertSplitLayout(At(), {}, "a");
  EXPECT_EQ(f.store.Tree("S")[0].layout, "vertical");
}

// A bookmark never given a layout reads side by side (Mac layout ??
// .vertical), so converting makes it stacked.
TEST(BookmarkActionsTest, ConvertOfAnUnsetLayoutStoresHorizontal) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.ConvertSplitLayout(At(), {}, "a");
  EXPECT_EQ(f.store.Tree("S")[0].layout, "horizontal");
}

TEST(BookmarkActionsTest, ConvertChangesTheLiveSplitBoundToTheBookmark) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs = Panes("s1", {9000, 9001}, 9000);
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  f.actions.ConvertSplitLayout(At(), tabs, "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"layout 7 s1 horizontal"}));
  EXPECT_EQ(f.store.Tree("S")[0].layout, "horizontal");
  f.backend.calls.clear();
  f.actions.ConvertSplitLayout(At(), tabs, "a");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"layout 7 s1 vertical"}));
}

// A split the bookmark's press opened but that no report shows is not live:
// only the record changes.
TEST(BookmarkActionsTest, ConvertWithoutALiveBoundSplitOnlyChangesTheRecord) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  f.backend.calls.clear();
  f.actions.ConvertSplitLayout(At(), {Tab(1, "https://x/", "", true)}, "a");
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_EQ(f.store.Tree("S")[0].layout, "horizontal");
}

// A split that is not the bookmark's (an unbound duplicate) is left alone.
TEST(BookmarkActionsTest, ConvertLeavesAnUnboundDuplicateSplitAlone) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.OpenSplitInNewTab(At(), "a");
  const std::vector<TabItem> tabs = Panes("s1", {9000, 9001});
  f.backend.calls.clear();
  f.actions.ConvertSplitLayout(At(), tabs, "a");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, ConvertDoesNothingWhenTheStoreRefuses) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs = Panes("s1", {9000, 9001}, 9000);
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  f.store.succeed = false;
  f.actions.ConvertSplitLayout(At(), tabs, "a");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(BookmarkActionsTest, ConvertOfAPlainBookmarkOrAFolderDoesNothing) {
  Fixture f;
  f.store.Tree("S") = {Mark("m", "", "https://m/"), Folder("f", "")};
  f.actions.ConvertSplitLayout(At(), {}, "m");
  f.actions.ConvertSplitLayout(At(), {}, "f");
  EXPECT_TRUE(f.store.calls.empty());
}

// --- A bound split across Ctrl+W and a restart ----------------------------

// Mac CommandDispatcher.swift:233-239 and closeSplitSavedInSidebar
// (BrowserState+Split.swift:885-895): Ctrl+W on any pane of a split a
// bookmark is bound to closes every pane, in a split of two and of three.
TEST(BookmarkActionsTest, CtrlWOnAPaneOfABoundSplitClosesEveryPane) {
  Fixture f;
  f.store.Tree("S") = {
      SplitMark("a", {"https://a/", "https://b/"}),
      SplitMark("c", {"https://c/", "https://d/", "https://e/"})};
  f.actions.Click(At(), {}, "a");
  std::vector<TabItem> tabs = Panes("s1", {9000, 9001}, 9001);
  f.actions.View(At(), tabs, "S");
  f.backend.calls.clear();
  EXPECT_TRUE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 9001));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 9000", "close 7 9001"}));
  f.actions.View(At(), {}, "S");
  f.actions.Click(At(), {}, "c");
  tabs = Panes("s2", {9002, 9003, 9004}, 9003);
  EXPECT_EQ(f.actions.View(At(), tabs, "S").section.rows[1].tab, 9002);
  f.backend.calls.clear();
  EXPECT_TRUE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 9003));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 9002", "close 7 9003",
                                      "close 7 9004"}));
}

// closeSplitSavedInSidebar hands back what it does not own (BrowserState+
// Split.swift:891): a pane of an ordinary split, a tab outside a split, a
// pane bound in another Browser.
TEST(BookmarkActionsTest, CtrlWOnAnOrdinarySplitOrALoneTabIsLeftToChromium) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(8), {}, "a");
  f.actions.View(At(8), Panes("s1", {9000, 9001}), "S");
  const std::vector<TabItem> tabs = Plus(
      Panes("s2", {5, 6}, 6), {Tab(1, "https://x/"), Tab(9000, "https://a/")});
  f.backend.calls.clear();
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 6));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 1));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 9000));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 404));
  EXPECT_TRUE(f.backend.calls.empty());
}

// A closed Browser's bindings leave the map (Mac's map is the
// window's own, TabDraggingSession.swift:491): a report naming that Browser
// afterwards binds nothing.
TEST(BookmarkActionsTest, ForgetBrowserDropsItsBindings) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  ASSERT_EQ(
      f.actions.View(At(), Panes("s1", {9000, 9001}), "S").section.rows[0].tab,
      9000);
  f.actions.ForgetBrowser(7);
  const BookmarkView view =
      f.actions.View(At(), Panes("s1", {9000, 9001}), "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{9000, 9001}));
}

using Saved = std::map<std::string, std::string>;

// Mac saves every binding with the account as [split id: bookmark guid]
// (BrowserState+Bookmark.swift:519-539, :554-577); one that ends because its
// split is gone stays saved (quit and a closing window take the splits apart
// first, :559-566).
TEST(BookmarkActionsTest, ABindingIsSavedAndOneWhoseSplitWentIsKept) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  f.actions.View(At(), Panes("s1", {9000, 9001}), "S");
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
  // The split closed: the binding ends, the saved one stays.
  f.actions.View(At(), {Tab(1, "https://x/", "", true)}, "S");
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
  // So does a closed Browser's.
  f.actions.Click(At(8), {}, "a");
  f.actions.ForgetBrowser(8);
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}, {"s2", "a"}}));
}

// A binding that ends while its split is still up was ended on purpose and
// is no longer saved (BrowserState+Bookmark.swift:559-574): deleting the
// bookmark.
TEST(BookmarkActionsTest, ABindingEndedWithItsSplitUpIsForgotten) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  const std::vector<TabItem> tabs = Panes("s1", {9000, 9001});
  f.actions.View(At(), tabs, "S");
  ASSERT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
  f.actions.Delete(At(), tabs, "a");
  EXPECT_TRUE(f.store.split_bindings.empty());
}

// What the previous run saved is taken out at first use, so that only this
// run's bindings are saved from then on (BrowserState+Bookmark.swift:
// 526-551).
TEST(BookmarkActionsTest, ThePreviousRunIsTakenOutAtFirstUse) {
  Fixture f;
  f.store.split_bindings = {{"old", "x"}};
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(), {}, "a");
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
}

// Mac saves nothing for an incognito window (BrowserState+Bookmark.swift:
// 543, :555).
TEST(BookmarkActionsTest, AnIncognitoSpaceSavesNothing) {
  Fixture f;
  f.store.split_bindings = {{"old", "x"}};
  f.store.Tree("space.incognito.1") = {
      SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(7, "space.incognito.1"), {}, "a");
  f.actions.View(At(7, "space.incognito.1"), Panes("s1", {9000, 9001}), "S");
  EXPECT_EQ(f.store.split_bindings, (Saved{{"old", "x"}}));
  EXPECT_EQ(f.store.split_binding_writes, 0);
}

// Mac bindRestoredSplitToItsBookmark (BrowserState+Bookmark.swift:579-603,
// called for each split of a restored window, BrowserState.swift:5818): the
// split that session restore brings back under its id is the bookmark's
// again; the row reads open, its panes are not listed, and a press opens
// nothing. Only this run's bindings are saved from then on (:540-551).
TEST(BookmarkActionsTest, ARestoredSplitTakesItsBookmarkBack) {
  Fixture f;
  f.store.split_bindings = {{"s1", "a"}, {"gone", "a"}};
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  const std::vector<TabItem> tabs =
      Plus({Tab(1, "https://x/")}, Panes("s1", {41, 42}, 42));
  const BookmarkView view = f.actions.View(At(), tabs, "S", true);
  ASSERT_EQ(view.section.rows.size(), 1u);
  EXPECT_EQ(view.section.rows[0].tab, 41);
  EXPECT_TRUE(view.section.rows[0].active);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{1}));
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
  f.backend.calls.clear();
  f.actions.Click(At(), tabs, "a");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"activate 7 41"}));
}

// A split that arrives outside a restore (Mac
// dropSavedSplitBookmarkBindingIfUnbound, BrowserState+Split.swift:520-525) is
// an ordinary split and its saved binding goes, so no later restore binds it.
TEST(BookmarkActionsTest, ASplitArrivingOutsideARestoreDropsItsSavedBinding) {
  Fixture f;
  f.store.split_bindings = {{"s1", "a"}};
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  const BookmarkView view =
      f.actions.View(At(), Panes("s1", {41, 42}, 42), "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{41, 42}));
  EXPECT_TRUE(f.store.split_bindings.empty());
  EXPECT_EQ(f.actions.View(At(8), Panes("s1", {41, 42}, 42), "S", true)
                .section.rows[0]
                .tab,
            0);
}

// A restored split whose bookmark is gone, or whose bookmark already holds
// another split in this Browser, stays ordinary and its saved binding goes
// (BrowserState+Bookmark.swift:592-597, then :605-615).
TEST(BookmarkActionsTest, ARestoredSplitWhoseBookmarkIsGoneOrTakenStaysNormal) {
  Fixture f;
  f.store.split_bindings = {{"s1", "a"}, {"s2", "a"}, {"s3", "z"}};
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  const BookmarkView view =
      f.actions.View(At(),
                     Plus(Plus(Panes("s1", {41, 42}), Panes("s2", {43, 44})),
                          Panes("s3", {45, 46})),
                     "S", true);
  EXPECT_EQ(view.section.rows[0].tab, 41);
  EXPECT_EQ(Ids(view.normal), (std::vector<int32_t>{43, 44, 45, 46}));
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
}

// A parked Space's window is rebuilt when its Space is opened: its split
// takes its bookmark back then, from what this run took out of the previous
// one (BrowserState+Bookmark.swift:526-529, :587-588).
TEST(BookmarkActionsTest, AParkedSpacesBindingWaitsForItsBrowser) {
  Fixture f;
  f.store.split_bindings = {{"s1", "a"}, {"s2", "b"}};
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"}),
                       SplitMark("b", {"https://c/", "https://d/"})};
  f.actions.View(At(7), Panes("s1", {41, 42}), "S", true);
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
  // Later the parked window comes back as Browser 9.
  const BookmarkView view =
      f.actions.View(At(9), Panes("s2", {51, 52}), "S", true);
  EXPECT_EQ(view.section.rows[1].tab, 51);
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}, {"s2", "b"}}));
}

// A window closed and reopened by the undo stack is a restore too (Mac
// BrowserState+Bookmark.swift:579-583): the binding its close kept binds the
// split again.
TEST(BookmarkActionsTest, AWindowReopenedAfterItsCloseGetsItsBindingBack) {
  Fixture f;
  f.store.Tree("S") = {SplitMark("a", {"https://a/", "https://b/"})};
  f.actions.Click(At(7), {}, "a");
  f.actions.View(At(7), Panes("s1", {9000, 9001}), "S");
  f.actions.ForgetBrowser(7);
  EXPECT_EQ(f.actions.View(At(8), Panes("s1", {61, 62}), "S", true)
                .section.rows[0]
                .tab,
            61);
}

// Mac restores nothing in an incognito window (BrowserState+Bookmark.swift:
// 585).
TEST(BookmarkActionsTest, AnIncognitoSpaceRestoresNothing) {
  Fixture f;
  f.store.split_bindings = {{"s1", "a"}};
  f.store.Tree("space.incognito.1") = {
      SplitMark("a", {"https://a/", "https://b/"})};
  const BookmarkView view = f.actions.View(At(7, "space.incognito.1"),
                                           Panes("s1", {41, 42}), "S", true);
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(f.store.split_bindings, (Saved{{"s1", "a"}}));
}

}  // namespace
}  // namespace phi_client
