// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/pinned_tabs.h"
#include <cstdint>
#include "client/tab_state.h"

#include <set>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

PinRecord Rec(const char* guid, const char* url) {
  PinRecord r;
  r.guid = guid;
  r.url = url;
  r.title = guid;
  return r;
}

TabItem Tab(int id, const char* tag = "") {
  TabItem t;
  t.id = id;
  t.url = "https://example.com/";
  t.tag = tag;
  return t;
}

std::vector<int32_t> Ids(const std::vector<TabItem>& tabs) {
  std::vector<int32_t> ids;
  ids.reserve(tabs.size());
  for (const TabItem& t : tabs) {
    ids.push_back(t.id);
  }
  return ids;
}

TEST(PinnedViewTest, RecordsWithoutTabsAreClosedCellsInRecordOrder) {
  const PinnedView v = BuildPinnedView(
      {Rec("B", "https://b/"), Rec("A", "https://a/")}, {Tab(1), Tab(2)}, {});
  ASSERT_EQ(v.cells.size(), 2u);
  EXPECT_EQ(v.cells[0].record.guid, "B");
  EXPECT_EQ(v.cells[0].tab, 0);
  EXPECT_EQ(v.cells[1].record.guid, "A");
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1, 2}));
}

TEST(PinnedViewTest, ABoundTabIsTheCellsAndLeavesTheNormalList) {
  TabItem bound = Tab(2, "A");
  bound.active = true;
  bound.unloaded = true;
  bound.favicon = 7;
  const PinnedView v =
      BuildPinnedView({Rec("A", "https://a/")}, {Tab(1), bound, Tab(3)}, {});
  ASSERT_EQ(v.cells.size(), 1u);
  EXPECT_EQ(v.cells[0].tab, 2);
  EXPECT_TRUE(v.cells[0].active);
  EXPECT_TRUE(v.cells[0].unloaded);
  EXPECT_EQ(v.cells[0].favicon, 7u);
  EXPECT_EQ(v.cells[0].tab_url, "https://example.com/");
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1, 3}));
}

TEST(PinnedViewTest, ASecondTabWithTheSameMarkIsANormalTab) {
  const PinnedView v =
      BuildPinnedView({Rec("A", "https://a/")}, {Tab(1, "A"), Tab(2, "A")}, {});
  EXPECT_EQ(v.cells[0].tab, 1);
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{2}));
  EXPECT_TRUE(v.orphans.empty());
}

TEST(PinnedViewTest, ATabBeingBoundIsShownNowhere) {
  const PinnedView v = BuildPinnedView({Rec("A", "https://a/")},
                                       {Tab(1), Tab(2)}, std::set<int32_t>{2});
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1}));
  EXPECT_EQ(v.cells[0].tab, 0);
}

TEST(PinnedViewTest, AMarkNamingNoRecordIsANormalTabAndAnOrphan) {
  const PinnedView v = BuildPinnedView({Rec("A", "https://a/")},
                                       {Tab(1, "GONE"), Tab(2, "A")}, {});
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1}));
  EXPECT_EQ(v.orphans, (std::vector<int32_t>{1}));
}

TEST(PinnedViewTest, AMarkAnotherRecordKindClaimsIsNotAnOrphan) {
  // Split bookmarks mark their tabs with their own guids: the owner is asked.
  const PinnedView v = BuildPinnedView(
      {}, {Tab(1, "BOOKMARK"), Tab(2, "GONE")}, {},
      [](const std::string& mark) { return mark == "BOOKMARK"; });
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1, 2}));
  EXPECT_EQ(v.orphans, (std::vector<int32_t>{2}));
}

TEST(PinnedViewTest, APeekMarkerIsNotAnOrphan) {
  const PinnedView v = BuildPinnedView({}, {Tab(1, "phi-peek:abc")}, {});
  EXPECT_EQ(Ids(v.normal), (std::vector<int32_t>{1}));
  EXPECT_TRUE(v.orphans.empty());
}

// A cell takes its bound tab's agent mark (the drive
// table's, set by the controller), so the grid can show Mac's badge
// (PinnedTabItem.swift:332-342).
TEST(PinnedViewTest, ACellTakesItsTabsAgentMark) {
  TabItem driven = Tab(2, "A");
  driven.agent = true;
  const PinnedView v =
      BuildPinnedView({Rec("A", "https://a/"), Rec("B", "https://b/")},
                      {driven, Tab(3, "B")}, {});
  ASSERT_EQ(v.cells.size(), 2u);
  EXPECT_TRUE(v.cells[0].agent);
  EXPECT_FALSE(v.cells[1].agent);
}

}  // namespace
}  // namespace phi_client
