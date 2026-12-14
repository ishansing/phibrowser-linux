// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/bookmark_tabs.h"
#include <cstdint>
#include <string>
#include <vector>
#include "client/bookmark_store.h"

#include "client/tab_state.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

BookmarkNode Mark(const char* guid,
                  const char* parent,
                  const char* url = "https://u/") {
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

TabItem Tab(int id, const char* tag = "", bool active = false) {
  TabItem t;
  t.id = id;
  t.tag = tag;
  t.url = "https://page/" + std::to_string(id);
  t.active = active;
  return t;
}

std::vector<std::string> Guids(const BookmarkSection& section) {
  std::vector<std::string> out;
  out.reserve(section.rows.size());
  for (const BookmarkRow& row : section.rows) {
    out.push_back(row.node.guid);
  }
  return out;
}

TEST(BookmarkTabsTest, NothingInTheTreeShowsNoSection) {
  const BookmarkView view =
      BuildBookmarkView({}, {Tab(1), Tab(2)}, {}, false, "Work");
  EXPECT_FALSE(view.section.shown);
  EXPECT_TRUE(view.section.rows.empty());
  EXPECT_EQ(view.normal.size(), 2u);
}

TEST(BookmarkTabsTest, RowsFollowTheTreeWithTheirLevel) {
  const std::vector<BookmarkNode> nodes = {Mark("a", ""), Folder("f", ""),
                                           Mark("b", "f"), Folder("g", "f"),
                                           Mark("c", "g")};
  const BookmarkView view = BuildBookmarkView(nodes, {}, {"f", "g"},
                                              /*root_collapsed=*/false, "Work");
  EXPECT_TRUE(view.section.shown);
  EXPECT_EQ(view.section.title, "Work");
  EXPECT_EQ(Guids(view.section),
            (std::vector<std::string>{"a", "f", "b", "g", "c"}));
  EXPECT_EQ(view.section.rows[0].level, 1);
  EXPECT_EQ(view.section.rows[2].level, 2);
  EXPECT_EQ(view.section.rows[4].level, 3);
  EXPECT_TRUE(view.section.rows[1].expanded);
  EXPECT_FALSE(view.section.rows[0].expanded);
}

TEST(BookmarkTabsTest, ACollapsedFolderHidesItsDescendantsOnly) {
  const std::vector<BookmarkNode> nodes = {Folder("f", ""), Folder("g", "f"),
                                           Mark("c", "g"), Mark("d", "")};
  // f is collapsed although g (inside it) is remembered as expanded.
  const BookmarkView view =
      BuildBookmarkView(nodes, {}, {"g"}, /*root_collapsed=*/false, "S");
  EXPECT_EQ(Guids(view.section), (std::vector<std::string>{"f", "d"}));
  EXPECT_FALSE(view.section.rows[0].expanded);
}

TEST(BookmarkTabsTest, ACollapsedSectionKeepsTheHeaderAndNoRows) {
  const std::vector<BookmarkNode> nodes = {Mark("a", "")};
  const BookmarkView view =
      BuildBookmarkView(nodes, {}, {}, /*root_collapsed=*/true, "S");
  EXPECT_TRUE(view.section.shown);
  EXPECT_FALSE(view.section.expanded);
  EXPECT_TRUE(view.section.rows.empty());
}

TEST(BookmarkTabsTest, ATabMarkedWithABookmarkBelongsToItsRow) {
  const std::vector<BookmarkNode> nodes = {Mark("a", ""), Mark("b", "")};
  const BookmarkView view = BuildBookmarkView(
      nodes, {Tab(1), Tab(2, "b", true), Tab(3)}, {}, false, "S");
  EXPECT_EQ(view.section.rows[0].tab, 0);
  EXPECT_EQ(view.section.rows[1].tab, 2);
  EXPECT_TRUE(view.section.rows[1].active);
  EXPECT_EQ(view.section.rows[1].tab_url, "https://page/2");
  ASSERT_EQ(view.normal.size(), 2u);
  EXPECT_EQ(view.normal[0].id, 1);
  EXPECT_EQ(view.normal[1].id, 3);
}

TEST(BookmarkTabsTest, TheTabOfAHiddenRowIsStillNotANormalTab) {
  const std::vector<BookmarkNode> nodes = {Folder("f", ""), Mark("b", "f")};
  const BookmarkView closed =
      BuildBookmarkView(nodes, {Tab(5, "b")}, {}, false, "S");
  EXPECT_TRUE(closed.normal.empty());
  const BookmarkView hidden_section =
      BuildBookmarkView(nodes, {Tab(5, "b")}, {"f"}, true, "S");
  EXPECT_TRUE(hidden_section.normal.empty());
}

TEST(BookmarkTabsTest, OfTwoTabsWithOneMarkTheFirstIsTheRowsAndTheOtherNormal) {
  const std::vector<BookmarkNode> nodes = {Mark("a", "")};
  const BookmarkView view =
      BuildBookmarkView(nodes, {Tab(1, "a"), Tab(2, "a")}, {}, false, "S");
  EXPECT_EQ(view.section.rows[0].tab, 1);
  ASSERT_EQ(view.normal.size(), 1u);
  EXPECT_EQ(view.normal[0].id, 2);
}

TEST(BookmarkTabsTest, AMarkNamingAFolderOrNothingIsNotARowsTab) {
  const std::vector<BookmarkNode> nodes = {Folder("f", ""), Mark("a", "")};
  const BookmarkView view =
      BuildBookmarkView(nodes, {Tab(1, "f"), Tab(2, "gone")}, {}, false, "S");
  EXPECT_EQ(view.normal.size(), 2u);
  EXPECT_EQ(view.section.rows[0].tab, 0);
}

TEST(BookmarkTabsTest, TheRowShowsTheSavedTitleNotThePages) {
  const std::vector<BookmarkNode> nodes = {Mark("a", "", "https://saved/")};
  TabItem tab = Tab(1, "a");
  tab.title = "page title";
  const BookmarkView view = BuildBookmarkView(nodes, {tab}, {}, false, "S");
  EXPECT_EQ(view.section.rows[0].node.title, "t-a");
  EXPECT_EQ(view.section.rows[0].node.url, "https://saved/");
}

TEST(BookmarkTabsTest, ANodeWhoseParentIsMissingIsShownAtTheTopLevel) {
  const std::vector<BookmarkNode> nodes = {Mark("a", "lost")};
  const BookmarkView view = BuildBookmarkView(nodes, {}, {}, false, "S");
  ASSERT_EQ(view.section.rows.size(), 1u);
  EXPECT_EQ(view.section.rows[0].level, 1);
}

// The panes of the split bound to a split bookmark belong
// to its row, also inside a folded folder; a tab still marked with that
// bookmark (a page an older library opened for it) is then a normal tab, and
// a split with another id is not the row's.
TEST(BookmarkTabsTest, TheBoundSplitsPanesAreTheRowsAndAMarkedTabIsNot) {
  BookmarkNode split = Mark("a", "f");
  split.panes = {{"https://b/", ""}};
  std::vector<TabItem> tabs = {Tab(1, "a"), Tab(2), Tab(3), Tab(4), Tab(5)};
  tabs[1].split_id = "s1";
  tabs[2].split_id = "s1";
  tabs[2].active = true;
  tabs[3].split_id = "s2";
  tabs[4].split_id = "s2";
  const BookmarkView view = BuildBookmarkView({Folder("f", ""), split}, tabs,
                                              {}, false, "Work", {{"a", "s1"}});
  ASSERT_EQ(view.bound.size(), 1u);
  EXPECT_EQ(view.bound[0].tab, 2);
  EXPECT_TRUE(view.bound[0].active);
  // Each other pane's tab, in slot order (Mac BookmarkCellView.swift:
  // 702-708: the second pane's favicon and mute button are its live tab's).
  ASSERT_EQ(view.bound[0].pane_tabs.size(), 1u);
  EXPECT_EQ(view.bound[0].pane_tabs[0].tab, 3);
  std::vector<int32_t> normal;
  normal.reserve(view.normal.size());
  for (const TabItem& tab : view.normal) {
    normal.push_back(tab.id);
  }
  EXPECT_EQ(normal, (std::vector<int32_t>{1, 4, 5}));
}

// A row takes its tab's agent mark, and a bound split's
// other panes theirs (Mac BookmarkCellView.swift:1347-1350 merges the panes'
// badges into one).
TEST(BookmarkTabsTest, ARowAndItsPanesTakeTheirTabsAgentMarks) {
  BookmarkNode split = Mark("a", "");
  split.panes = {{"https://b/", ""}};
  std::vector<TabItem> tabs = {Tab(1, "b"), Tab(2), Tab(3), Tab(4, "c")};
  tabs[0].agent = true;
  tabs[1].split_id = "s1";
  tabs[2].split_id = "s1";
  tabs[2].agent = true;
  const BookmarkView view =
      BuildBookmarkView({split, Mark("b", ""), Mark("c", "")}, tabs, {}, false,
                        "Work", {{"a", "s1"}});
  ASSERT_EQ(view.section.rows.size(), 3u);
  EXPECT_FALSE(view.section.rows[0].agent);
  ASSERT_EQ(view.section.rows[0].pane_tabs.size(), 1u);
  EXPECT_TRUE(view.section.rows[0].pane_tabs[0].agent);
  EXPECT_TRUE(view.section.rows[1].agent);
  EXPECT_FALSE(view.section.rows[2].agent);
}

}  // namespace
}  // namespace phi_client
