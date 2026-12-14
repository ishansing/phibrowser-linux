// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/link_tab_grouping.h"

#include <cstdint>
#include <string>
#include <vector>

#include "client/tab_state.h"
#include "client/test/fake_tab_backend.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kWindow = 7;

TabItem Tab(int32_t id,
            const char* title,
            const char* url = "http://127.0.0.1:8000/x",
            const char* group = "") {
  TabItem item;
  item.id = id;
  item.title = title;
  item.url = url;
  item.group_id = group;
  return item;
}

TabGroup Group(const char* id) {
  TabGroup group;
  group.id = id;
  return group;
}

// A window: `items` is the strip, `normal` the normal list.
struct Window {
  std::vector<TabItem> items;
  std::vector<TabItem> normal;
  std::vector<TabGroup> groups;
  bool applies = true;
  LinkGroupingView View() const { return {applies, items, normal, groups}; }
};

class LinkTabGroupingTest : public testing::Test {
 protected:
  void Opened(const Window& window,
              int32_t tab,
              int32_t opener,
              const char* terms = "") {
    grouping_.OnLinkTab({kWindow, tab, opener, terms}, window.View(), backend_);
  }
  LinkTabGrouping grouping_;
  FakeTabBackend backend_;
};

// ---- the normal opener

TEST_F(LinkTabGroupingTest, SettingOffOrWindowNotAllowedCallsNothing) {
  Window w;
  w.items = w.normal = {Tab(1, "A"), Tab(2, "B")};
  w.applies = false;
  Opened(w, 2, 1);
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(LinkTabGroupingTest, NormalOpenerFormsOneGroupOfBothThenNamesIt) {
  Window w;
  w.items = w.normal = {Tab(1, "Page A"), Tab(2, "Link")};
  Opened(w, 2, 1);
  EXPECT_EQ(backend_.calls, (std::vector<std::string>{
                                "group_of 7 1,2", "group_rename 7 g1 Page A"}));
}

TEST_F(LinkTabGroupingTest, NewTabAlreadyInAGroupCallsNothing) {
  Window w;
  w.items = w.normal = {Tab(1, "A", "http://h/", "g9"),
                        Tab(2, "B", "http://h/", "g9")};
  w.groups = {Group("g9")};
  Opened(w, 2, 1);
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(LinkTabGroupingTest, GroupedOpenerWithUngroupedNewTabCallsNothing) {
  Window w;
  w.items = w.normal = {Tab(1, "A", "http://h/", "g9"), Tab(2, "B")};
  w.groups = {Group("g9")};
  Opened(w, 2, 1);
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(LinkTabGroupingTest, UnknownOpenerOrNewTabOutsideTheNormalListIsLeft) {
  Window w;
  w.items = {Tab(1, "A"), Tab(2, "B"), Tab(3, "P")};
  w.normal = {Tab(1, "A"), Tab(2, "B")};
  Opened(w, 2, 99);  // The opener is not a live tab.
  Opened(w, 3, 1);   // The new tab is a pinned one.
  EXPECT_TRUE(backend_.calls.empty());
}

TEST_F(LinkTabGroupingTest, RefusedCreationCallsNothingElse) {
  Window w;
  w.items = w.normal = {Tab(1, "A"), Tab(2, "B")};
  backend_.actions_succeed = false;
  Opened(w, 2, 1);
  EXPECT_EQ(backend_.calls, (std::vector<std::string>{"group_of 7 1,2"}));
}

// ---- the name's four sources

TEST_F(LinkTabGroupingTest, NameIsTheSearchTermsFirst) {
  EXPECT_EQ(LinkGroupName("cats", "Title", "http://h.example/"), "cats");
}

TEST_F(LinkTabGroupingTest, NameIsTheTrimmedTitleSecond) {
  EXPECT_EQ(LinkGroupName("", " \t Title \n", "http://h.example/"), "Title");
}

TEST_F(LinkTabGroupingTest, NameIsTheSiteThird) {
  EXPECT_EQ(LinkGroupName("", " ", "http://127.0.0.1:8000/x"), "127.0.0.1");
  EXPECT_EQ(LinkGroupName("", "", "https://www.example.com/a"), "example.com");
  EXPECT_EQ(LinkGroupName("", "", "chrome://settings/x"), "settings");
  EXPECT_EQ(LinkGroupName("", "", "https://user@sub.example.com:8443/a?q#f"),
            "sub.example.com");
}

TEST_F(LinkTabGroupingTest, NameIsNothingLast) {
  EXPECT_EQ(LinkGroupName("", "", ""), "");
  EXPECT_EQ(LinkGroupName("", "", "chrome-extension://abcd/page.html"), "");
}

TEST_F(LinkTabGroupingTest, NoNameMeansNoRenameCall) {
  Window w;
  w.items = w.normal = {Tab(1, "  ", ""), Tab(2, "B")};
  Opened(w, 2, 1);
  EXPECT_EQ(backend_.calls, (std::vector<std::string>{"group_of 7 1,2"}));
}

TEST_F(LinkTabGroupingTest, SearchTermsNameTheGroup) {
  Window w;
  w.items = w.normal = {Tab(1, "Results"), Tab(2, "B")};
  Opened(w, 2, 1, "cats");
  EXPECT_EQ(backend_.calls.back(), "group_rename 7 g1 cats");
}

// ---- a pinned or bookmark opener

TEST_F(LinkTabGroupingTest, PinnedOpenerFormsAGroupForTheNewTabAlone) {
  Window w;
  w.items = {Tab(1, "P"), Tab(2, "L1"), Tab(3, "L2")};
  w.normal = {Tab(2, "L1"), Tab(3, "L2")};
  Opened(w, 2, 1);
  EXPECT_EQ(backend_.calls,
            (std::vector<std::string>{"group_of 7 2", "group_rename 7 g1 P"}));
  // The second link of the same opener joins that group.
  backend_.calls.clear();
  w.groups = {Group("g1")};
  w.items[1].group_id = w.normal[0].group_id = "g1";
  Opened(w, 3, 1);
  EXPECT_EQ(backend_.calls, (std::vector<std::string>{"group_add 7 g1 3"}));
}

TEST_F(LinkTabGroupingTest, BookmarkOpenerBehavesTheSameWay) {
  Window w;
  w.items = {Tab(1, "Bm", "http://h/", ""), Tab(2, "L1")};
  w.items[0].tag = "bookmark-guid";
  w.normal = {Tab(2, "L1")};
  Opened(w, 2, 1);
  EXPECT_EQ(backend_.calls.front(), "group_of 7 2");
}

TEST_F(LinkTabGroupingTest, AGoneGroupStartsAnewForThePinnedOpener) {
  Window w;
  w.items = {Tab(1, "P"), Tab(2, "L1"), Tab(3, "L2")};
  w.normal = {Tab(2, "L1"), Tab(3, "L2")};
  Opened(w, 2, 1);
  backend_.calls.clear();
  // The group is gone: the groups list does not have g1 any more.
  Opened(w, 3, 1);
  EXPECT_EQ(backend_.calls.front(), "group_of 7 3");
}

TEST_F(LinkTabGroupingTest, AClosedOpenerIsForgottenAndItsIdStartsAnew) {
  Window w;
  w.items = {Tab(1, "P"), Tab(2, "L1"), Tab(3, "L2"), Tab(4, "P2"),
             Tab(5, "L3")};
  w.normal = {Tab(2, "L1"), Tab(3, "L2"), Tab(5, "L3")};
  w.groups = {Group("g1")};
  Opened(w, 2, 1);  // g1 for P.
  w.items[1].group_id = w.normal[0].group_id = "g1";
  // P closes; the next use (a link of another pinned opener) drops its entry.
  Window closed = w;
  closed.items.erase(closed.items.begin());
  Opened(closed, 5, 4);  // g2 for P2.
  backend_.calls.clear();
  // A tab with P's id is live again: its link starts a group anew.
  Opened(w, 3, 1);
  EXPECT_EQ(backend_.calls.front(), "group_of 7 3");
}

TEST_F(LinkTabGroupingTest, RefusedCreationIsNotRemembered) {
  Window w;
  w.items = {Tab(1, "P"), Tab(2, "L1"), Tab(3, "L2")};
  w.normal = {Tab(2, "L1"), Tab(3, "L2")};
  backend_.actions_succeed = false;
  Opened(w, 2, 1);
  backend_.actions_succeed = true;
  backend_.calls.clear();
  Opened(w, 3, 1);
  EXPECT_EQ(backend_.calls.front(), "group_of 7 3");
}

TEST_F(LinkTabGroupingTest, RefusedJoinCallsNothingElse) {
  Window w;
  w.items = {Tab(1, "P"), Tab(2, "L1"), Tab(3, "L2")};
  w.normal = {Tab(2, "L1"), Tab(3, "L2")};
  w.groups = {Group("g1")};
  Opened(w, 2, 1);
  backend_.calls.clear();
  backend_.actions_succeed = false;
  Opened(w, 3, 1);
  EXPECT_EQ(backend_.calls, (std::vector<std::string>{"group_add 7 g1 3"}));
}

// ---- where a link of a pinned or bookmark tab lands

// A window whose pinned or bookmark tab 1 is in the strip but not in the
// normal list; Open() adds the new tab where Chromium put it (here: the end of
// the strip) and hands the link to the placement.
class LinkTabPlacementTest : public testing::Test {
 protected:
  LinkTabPlacementTest() {
    items_ = {Tab(1, "P"), Tab(2, "B")};
    normal_ = {Tab(2, "B")};
  }
  std::vector<std::string> Open(int32_t tab, int32_t opener) {
    items_.push_back(Tab(tab, "new"));
    normal_.push_back(Tab(tab, "new"));
    backend_.calls.clear();
    placement_.OnLinkTab({kWindow, tab, opener, ""}, items_, normal_, backend_);
    return backend_.calls;
  }
  // The strip after a call: the ids of the normal list in this order, the
  // pinned tab 1 first.
  void Order(const std::vector<int32_t>& ids) {
    normal_.clear();
    items_ = {Tab(1, "P")};
    for (int32_t id : ids) {
      normal_.push_back(Tab(id, "t"));
      items_.push_back(Tab(id, "t"));
    }
  }
  void Close(int32_t id) {
    auto is = [id](const TabItem& tab) { return tab.id == id; };
    std::erase_if(items_, is);
    std::erase_if(normal_, is);
  }
  using Calls = std::vector<std::string>;
  std::vector<TabItem> items_;
  std::vector<TabItem> normal_;
  LinkTabPlacement placement_;
  FakeTabBackend backend_;
};

TEST_F(LinkTabPlacementTest, TheFirstLinkGoesToTheTopOfTheNormalList) {
  EXPECT_EQ(Open(10, 1), Calls{"place 7 10 2"});
}

TEST_F(LinkTabPlacementTest, FurtherLinksStandAfterTheEarlierOnesInOrder) {
  Open(10, 1);
  Order({10, 2});
  EXPECT_EQ(Open(11, 1), Calls{"after 7 11 10 "});
  Order({10, 11, 2});
  EXPECT_EQ(Open(12, 1), Calls{"after 7 12 11 "});
}

TEST_F(LinkTabPlacementTest, AfterTheFirstOneClosedTheNextFollowsTheRest) {
  Open(10, 1);
  Order({10, 2});
  Open(11, 1);
  Order({10, 11, 2});
  Close(10);
  EXPECT_EQ(Open(12, 1), Calls{"after 7 12 11 "});
}

// 10 from the pinned tab, 20 from 10: 20 descends from the pinned tab too, also
// once 10 is gone (Chromium hands a closed tab's children to its opener).
TEST_F(LinkTabPlacementTest,
       ATabOpenedFromOneOfThemCountsAlsoWhenItsParentWent) {
  Open(10, 1);
  Order({10, 2});
  EXPECT_TRUE(Open(20, 10).empty());  // A normal opener: Chromium's place.
  Order({10, 20, 2});
  EXPECT_EQ(Open(11, 1), Calls{"after 7 11 20 "});
  Order({10, 20, 11, 2});
  Close(10);
  Close(11);
  EXPECT_EQ(Open(12, 1), Calls{"after 7 12 20 "});
}

TEST_F(LinkTabPlacementTest, AReopenedPinnedTabStartsAtTheTopAgain) {
  Open(10, 1);
  Order({2, 10});
  items_[0] = Tab(5, "P");  // The pinned tab closed and opened again.
  EXPECT_EQ(Open(11, 5), Calls{"place 7 11 2"});
}

TEST_F(LinkTabPlacementTest, ATabAlreadyInItsPlaceIsNotMoved) {
  Open(10, 1);
  // Chromium put 11 right after 10 already.
  Order({10, 11, 2});
  backend_.calls.clear();
  placement_.OnLinkTab({kWindow, 11, 1, ""}, items_, normal_, backend_);
  EXPECT_TRUE(backend_.calls.empty());
  // And the very first one that already tops the list.
  LinkTabPlacement fresh;
  fresh.OnLinkTab({kWindow, 10, 1, ""}, items_, normal_, backend_);
  EXPECT_TRUE(backend_.calls.empty());
}

// The last descendant inside a group that goes on: the tab lands past the
// group (Mac relocateInterloperOutOfGroupRun, BrowserState.swift:8211-8240).
// The framework would put a move into the group's middle before the group.
TEST_F(LinkTabPlacementTest,
       ADescendantInTheMiddleOfAGroupPutsItAfterTheGroup) {
  Open(10, 1);
  items_ = {Tab(1, "P")};
  normal_ = {Tab(10, "t", "http://h/", "g1"), Tab(30, "t", "http://h/", "g1"),
             Tab(2, "B")};
  items_.insert(items_.end(), normal_.begin(), normal_.end());
  EXPECT_EQ(Open(11, 1), Calls{"after 7 11 30 "});
}

TEST_F(LinkTabPlacementTest, ANormalOpenersLinkStaysWhereChromiumPutIt) {
  EXPECT_TRUE(Open(10, 2).empty());
}

TEST_F(LinkTabPlacementTest, AnUnknownOpenerOrAGroupedNewTabIsLeftAlone) {
  EXPECT_TRUE(Open(10, 99).empty());
  items_.push_back(Tab(11, "new"));
  normal_.push_back(Tab(11, "new", "http://h/", "g1"));
  backend_.calls.clear();
  placement_.OnLinkTab({kWindow, 11, 1, ""}, items_, normal_, backend_);
  EXPECT_TRUE(backend_.calls.empty());
}

}  // namespace
}  // namespace phi_client
