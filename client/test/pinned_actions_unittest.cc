// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/pinned_actions.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <sstream>
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

#include <string>
#include <utility>
#include <vector>

#include "client/test/fake_pin_store.h"
#include "client/test/fake_tab_backend.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

PinnedActions::Where At() {
  PinnedActions::Where w;
  w.instance = 7;
  w.profile_id = "P";
  w.space_id = "S";
  return w;
}

TabItem Tab(int id,
            const char* url,
            const char* tag = "",
            bool active = false) {
  TabItem t;
  t.id = id;
  t.url = url;
  t.title = std::string("title ") + url;
  t.tag = tag;
  t.active = active;
  return t;
}

PinRecord Rec(const char* guid, const char* url) {
  PinRecord r;
  r.guid = guid;
  r.url = url;
  return r;
}

struct Fixture {
  FakeTabBackend backend;
  FakePinStore store;
  PinnedActions actions{&backend, &store};
};

TEST(PinnedActionsTest, ClickOnAClosedCellOpensBindsAndKeepsTheSavedUrl) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://a/", "tag 7 9000 A",
                                      "keep 7 9000"}));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"seen A"}));
}

// A drag in the grid is one write of the store and no call of the tabs.
TEST(PinnedActionsTest, MoveAsksTheStoreOnceAndTellsOfARefusal) {
  Fixture f;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&problems](const std::string& text) { problems.push_back(text); });
  f.store.records = {Rec("A", "https://a/"), Rec("B", "https://b/"),
                     Rec("C", "https://c/")};
  f.actions.Move(At(), "A", "C");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"move unit A before C"}));
  EXPECT_EQ(f.store.moved_in, (std::pair<std::string, std::string>(
                                  At().profile_id, At().space_id)));
  EXPECT_EQ(f.store.records[1].guid, "A");
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_TRUE(problems.empty());
  f.store.succeed = false;
  f.actions.Move(At(), "A", "");
  EXPECT_EQ(f.store.calls.size(), 2u);
  EXPECT_EQ(problems.size(), 1u);
}

TEST(PinnedActionsTest, ReplacingTheSavedUrlKeepsTheIconThePageAlreadyHas) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 9);
  TabItem tab = Tab(1, "https://b/", "A");
  tab.favicon = 5;
  f.backend.favicons[1] = SolidFavicon(16, 16, 3);
  const auto keep = [&] {
    f.actions.SaveFavicons(At(), f.actions.View(At(), {tab}));
  };
  keep();
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 9).bgra);
  f.actions.ReplaceSavedUrl(At(), {tab}, "A");
  keep();
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 3).bgra);
}

TEST(PinnedActionsTest, AStoreThatIsNotUsableMakesNoOrphan) {
  Fixture f;
  f.store.usable = false;  // No records: not "every record was deleted".
  const PinnedView view = f.actions.View(At(), {Tab(1, "https://a/", "A")});
  EXPECT_TRUE(view.orphans.empty());
  // The control: the same tab with a usable store and no record is one.
  f.store.usable = true;
  EXPECT_EQ(f.actions.View(At(), {Tab(1, "https://a/", "A")}).orphans.size(),
            1u);
}

TEST(PinnedActionsTest, TheTabOfAHalfDoneBindIsHidden) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  const std::vector<TabItem> before = {Tab(1, "https://x/")};
  std::set<int32_t> hidden;
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("open", 0) == 0) {
      // The tab has arrived (as a callback inside OpenTab would show it), the
      // mark is not set yet.
      hidden =
          f.actions.Binding(7, {Tab(1, "https://x/"), Tab(9000, "https://a/")});
    }
  };
  f.actions.Click(At(), before, "A");
  EXPECT_EQ(hidden, (std::set<int32_t>{9000}));
  // Done: nothing is hidden any more.
  EXPECT_TRUE(
      f.actions.Binding(7, {Tab(1, "https://x/"), Tab(9000, "https://a/", "A")})
          .empty());
}

TEST(PinnedActionsTest, ClickOnAnOpenCellOnlySwitches) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Click(
      At(), {Tab(1, "https://x/", "", true), Tab(5, "https://a/", "A")}, "A");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"activate 7 5"}));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"seen A"}));
}

TEST(PinnedActionsTest, ClickThatCannotOpenBindsNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.backend.actions_succeed = false;
  f.actions.Click(At(), {}, "A");
  EXPECT_EQ(f.backend.CountCalls("tag"), 0);
}

TEST(PinnedActionsTest, ClickOnAnUnknownRecordDoesNothing) {
  Fixture f;
  f.actions.Click(At(), {Tab(1, "https://x/")}, "NOPE");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, PinMakesARecordFromTheTabAndMarksIt) {
  Fixture f;
  f.actions.Pin(At(), {Tab(5, "https://a/", "", true)}, 5);
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"create P S https://a/"}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 G1", "keep 7 5"}));
  EXPECT_EQ(f.store.records[0].title, "title https://a/");
}

TEST(PinnedActionsTest, ThePinnedTabIsHiddenWhilePinning) {
  Fixture f;
  std::set<int32_t> hidden;
  f.backend.on_call = [&](const std::string&) {
    hidden = f.actions.Binding(7, {Tab(5, "https://a/")});
  };
  f.actions.Pin(At(), {Tab(5, "https://a/")}, 5);
  EXPECT_EQ(hidden, (std::set<int32_t>{5}));
  EXPECT_TRUE(f.actions.Binding(7, {Tab(5, "https://a/", "G1")}).empty());
}

// A pane is not pinned by itself, which would leave the split
// half in the pinned strip (Mac pins a split as a unit, Tab+Sidebar.swift:
// 79-88; Pin Split is its own command).
TEST(PinnedActionsTest, PinOfATabInASplitDoesNothing) {
  Fixture f;
  TabItem tab = Tab(5, "https://a/");
  tab.split_id = "s1";
  tab.group_id = "g1";
  f.actions.Pin(At(), {tab}, 5);
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, ThatUrlTwiceMakesTwoRecords) {
  Fixture f;
  f.actions.Pin(At(), {Tab(5, "https://a/"), Tab(6, "https://a/")}, 5);
  f.actions.Pin(At(), {Tab(5, "https://a/", "G1"), Tab(6, "https://a/")}, 6);
  EXPECT_EQ(f.store.records.size(), 2u);
}

TEST(PinnedActionsTest, PinWhenTheStoreRefusesLeavesTheTabAlone) {
  Fixture f;
  f.store.succeed = false;
  f.actions.Pin(At(), {Tab(5, "https://a/")}, 5);
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, PinWhenTheMarkFailsRemovesTheRecordAgain) {
  Fixture f;
  f.backend.actions_succeed = false;
  f.actions.Pin(At(), {Tab(5, "https://a/")}, 5);
  EXPECT_TRUE(f.store.records.empty());
}

// Mac detachNormalTabFromGroupForPinning (BrowserState.swift:8405-8419):
// Phi's pinning bypasses Chromium's, so the tab leaves its group first.
TEST(PinnedActionsTest, PinOfAGroupedTabTakesItOutOfTheGroupBeforeMarking) {
  Fixture f;
  TabItem tab = Tab(5, "https://a/");
  tab.group_id = "g1";
  f.actions.Pin(At(), {tab}, 5);
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{"group_remove 7 5", "tag 7 5 G1", "keep 7 5"}));
}

TEST(PinnedActionsTest, PinWhenLeavingTheGroupFailsDoesNotMarkTheTab) {
  Fixture f;
  f.backend.actions_succeed = false;
  TabItem tab = Tab(5, "https://a/");
  tab.group_id = "g1";
  f.actions.Pin(At(), {tab}, 5);
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"group_remove 7 5"}));
  EXPECT_TRUE(f.store.records.empty());
}

TEST(PinnedActionsTest, PinOfABoundTabDoesNothing) {
  Fixture f;
  f.actions.Pin(At(), {Tab(5, "https://a/", "A")}, 5);
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

// Pin Split (Mac pinSplit, BrowserState+Split.swift:
// 1223-1285; persistPinnedSplit, :1309-1319; toggleSplitPinStatus appends,
// :1287-1312).
TabItem Pane(int id,
             const char* url,
             const char* split,
             const char* tag = "",
             bool active = false) {
  TabItem t = Tab(id, url, tag, active);
  t.split_id = split;
  return t;
}

TabSplit Split(const char* id,
               std::vector<int32_t> tabs,
               bool stacked = false) {
  TabSplit split;
  split.id = id;
  split.horizontal = stacked;
  split.tabs = std::move(tabs);
  return split;
}

TEST(PinnedActionsTest, PinSplitOfTwoMakesOneUnit) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.PinSplit(At(),
                     {Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1")},
                     Split("s1", {5, 6}));
  // One write for the unit (Mac BrowserState+Split.swift:1252-1258).
  EXPECT_EQ(
      f.store.calls,
      (std::vector<std::string>{"unit P S vertical https://l/ https://r/"}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 G1", "keep 7 5", "tag 7 6 G2",
                                      "keep 7 6"}));
  // Appended after the cells there were, the first pane first.
  ASSERT_EQ(f.store.records.size(), 3u);
  EXPECT_EQ(f.store.records[1].unit, (std::vector<std::string>{"G1", "G2"}));
  EXPECT_EQ(f.store.records[2].unit, (std::vector<std::string>{"G1", "G2"}));
}

TEST(PinnedActionsTest, PinSplitTakesThePanesInSlotOrderWithTheLayout) {
  Fixture f;
  f.actions.PinSplit(At(),
                     {Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1")},
                     Split("s1", {6, 5}, /*stacked=*/true));
  EXPECT_EQ(
      f.store.calls,
      (std::vector<std::string>{"unit P S horizontal https://r/ https://l/"}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 6 G1", "keep 7 6", "tag 7 5 G2",
                                      "keep 7 5"}));
}

// Every pane count of a split (Mac pinSplit has no pane-count condition,
// BrowserState+Split.swift:1220-1268): three and four panes are one unit in
// slot order, each pane bound to its record from the one answer.
TEST(PinnedActionsTest, PinSplitOfThreeOrFourPanesMakesOneUnit) {
  Fixture f;
  f.actions.PinSplit(At(),
                     {Pane(5, "https://a/", "s1"), Pane(6, "https://b/", "s1"),
                      Pane(8, "https://c/", "s1")},
                     Split("s1", {6, 8, 5}, /*stacked=*/true));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "unit P S horizontal https://b/ https://c/ https://a/"}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 6 G1", "keep 7 6", "tag 7 8 G2",
                                      "keep 7 8", "tag 7 5 G3", "keep 7 5"}));
  ASSERT_EQ(f.store.records.size(), 3u);
  EXPECT_EQ(f.store.records[0].unit,
            (std::vector<std::string>{"G1", "G2", "G3"}));

  Fixture four;
  four.actions.PinSplit(
      At(),
      {Pane(1, "https://a/", "s2"), Pane(2, "https://b/", "s2"),
       Pane(3, "https://c/", "s2"), Pane(4, "https://d/", "s2")},
      Split("s2", {1, 2, 3, 4}));
  EXPECT_EQ(four.store.calls,
            (std::vector<std::string>{"unit P S vertical https://a/ "
                                      "https://b/ https://c/ https://d/"}));
  ASSERT_EQ(four.store.records.size(), 4u);
  EXPECT_EQ(four.backend.CountCalls("tag 7 4 G4"), 1);
}

// Mac pinSplit takes the panes out of their tab group first
// (BrowserState+Split.swift:1243-1251).
TEST(PinnedActionsTest, PinSplitTakesGroupedPanesOutOfTheGroupFirst) {
  Fixture f;
  TabItem left = Pane(5, "https://l/", "s1");
  TabItem right = Pane(6, "https://r/", "s1");
  left.group_id = "g1";
  right.group_id = "g1";
  f.actions.PinSplit(At(), {left, right}, Split("s1", {5, 6}));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"group_remove 7 5", "group_remove 7 6",
                                      "tag 7 5 G1", "keep 7 5", "tag 7 6 G2",
                                      "keep 7 6"}));
}

// A store that keeps fewer panes in a unit than the split has (the old
// local store keeps pairs only) is asked before anything changes: the panes
// stay in their tab group and nothing is written.
TEST(PinnedActionsTest, PinSplitWiderThanTheStoreKeepsChangesNothing) {
  Fixture f;
  f.store.max_unit_panes = 2;
  TabItem a = Pane(5, "https://a/", "s1");
  TabItem b = Pane(6, "https://b/", "s1");
  TabItem c = Pane(7, "https://c/", "s1");
  a.group_id = b.group_id = c.group_id = "g1";
  f.actions.PinSplit(At(), {a, b, c}, Split("s1", {5, 6, 7}));
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_TRUE(f.actions.Binding(7, {a, b, c}).empty());
}

// A pane bound already, or one not in the list, is not pinned (Mac
// :1227-1230); nor a split of one pane or of more than four
// (SplitGroup.maxPaneCount, :111). Nothing is written then.
TEST(PinnedActionsTest, PinSplitThatCannotBeAUnitDoesNothing) {
  Fixture f;
  f.actions.PinSplit(At(),
                     {Pane(5, "https://l/", "s1"), Pane(6, "https://m/", "s1"),
                      Pane(7, "https://r/", "s1", "B")},
                     Split("s1", {5, 6, 7}));
  f.actions.PinSplit(
      At(), {Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1", "B")},
      Split("s1", {5, 6}));
  f.actions.PinSplit(At(), {Pane(5, "https://l/", "s1")}, Split("s1", {5, 6}));
  f.actions.PinSplit(At(), {Pane(5, "https://l/", "s1")}, Split("s1", {5}));
  std::vector<TabItem> five;
  for (int32_t id = 1; id <= 5; ++id) {
    five.push_back(Pane(id, "https://x/", "s1"));
  }
  f.actions.PinSplit(At(), five, Split("s1", {1, 2, 3, 4, 5}));
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, ThePanesAreHiddenWhileTheSplitIsPinned) {
  Fixture f;
  const std::vector<TabItem> tabs = {Pane(5, "https://l/", "s1"),
                                     Pane(6, "https://r/", "s1")};
  std::set<int32_t> hidden;
  f.backend.on_call = [&](const std::string&) {
    hidden = f.actions.Binding(7, tabs);
  };
  f.actions.PinSplit(At(), tabs, Split("s1", {5, 6}));
  EXPECT_EQ(hidden, (std::set<int32_t>{5, 6}));
  EXPECT_TRUE(f.actions.Binding(7, tabs).empty());
}

TEST(PinnedActionsTest, PinSplitWhoseUnitIsRefusedMarksNothing) {
  Fixture f;
  f.store.unit_succeeds = false;
  f.actions.PinSplit(At(),
                     {Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1")},
                     Split("s1", {5, 6}));
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, PinSplitWhoseMarkFailsTakesEverythingBack) {
  Fixture f;
  f.backend.actions_succeed = false;
  f.actions.PinSplit(At(),
                     {Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1")},
                     Split("s1", {5, 6}));
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_EQ(f.store.calls.back(), "remove unit G1");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"tag 7 5 G1"}));
}

PinRecord Paired(const char* guid,
                 const char* url,
                 const char* partner,
                 const char* layout = "vertical") {
  // The pairs here list the lesser guid first (L, then R).
  PinRecord r = Rec(guid, url);
  r.unit = std::string(guid) < partner
               ? std::vector<std::string>{guid, partner}
               : std::vector<std::string>{partner, guid};
  r.layout = layout;
  return r;
}

// Mac unpinSplitPanesIntoNormalList (BrowserState.swift:8817-): the records
// go, the panes lose their binding, the split moves to the new-tab position
// (the end of the list, :5545-5547) whole.
TEST(PinnedActionsTest, UnpinSplitOfALiveSplitFreesItWhole) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/"), Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(At(),
                       {Tab(1, "https://x/"), Pane(5, "https://l/", "s1", "L"),
                        Pane(6, "https://r/", "s1", "R")},
                       "R");
  // One write for the whole unit (Mac BrowserState.swift:9038).
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit L"}));
  ASSERT_EQ(f.store.records.size(), 1u);
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "unkeep 7 5", "tag 7 6 ",
                                      "unkeep 7 6", "toend 7 5"}));
}

// Unpin Split on a closed pinned split (Mac
// unpinClosedPinnedSplit, BrowserState+Split.swift:387-399): the records go
// and the addresses open as one normal split with the stored layout
// (openURLsAsSplit), where Duplicate Split puts one (the end of the list).
TEST(PinnedActionsTest, UnpinSplitOfAClosedPairOpensItAsOneNormalSplit) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/"),
                     Paired("L", "https://l/", "R", "horizontal"),
                     Paired("R", "https://r/", "L", "horizontal")};
  f.actions.UnpinSplit(At(), {Tab(1, "https://x/", "", true)}, "R");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit L"}));
  EXPECT_EQ(f.store.records.size(), 1u);
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://l/", "open 7 https://r/",
                                      "split 7 9001 9000",
                                      "layout 7 s1 horizontal"}));
}

// Half open (Mac movePinnedTabOut, BrowserState.swift:8770-8781): the open
// pane's tab is closed so no page is left twice, and the pair opens as for a
// closed one. Mac closes first; here the close comes after the new split is
// there (one task, the page sees only the end), so a refused record or a
// split that cannot open loses no page and a window's last tab never goes
// first.
TEST(PinnedActionsTest, UnpinSplitOfAHalfOpenPairClosesTheOpenPane) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(
      At(), {Tab(1, "https://x/", "", true), Tab(5, "https://l/", "L")}, "L");
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "unkeep 7 5",
                                      "open 7 https://l/", "open 7 https://r/",
                                      "split 7 9001 9000", "close 7 5"}));
}

TEST(PinnedActionsTest, AHalfOpenUnpinWhoseSplitCannotOpenKeepsTheOpenPage) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("split ", 0) == 0) {
      f.backend.actions_succeed = false;
    }
  };
  f.actions.UnpinSplit(At(), {Tab(5, "https://l/", "L")}, "L");
  EXPECT_EQ(f.backend.CountCalls("close"), 0);
}

TEST(PinnedActionsTest, AHalfOpenUnpinWhoseRecordIsRefusedClosesNothing) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.store.succeed = false;
  f.actions.UnpinSplit(At(), {Tab(5, "https://l/", "L")}, "L");
  EXPECT_EQ(f.store.records.size(), 2u);
  EXPECT_TRUE(f.backend.calls.empty());
}

// Mac needs every record's address (:389-392).
TEST(PinnedActionsTest, UnpinSplitOfAClosedPairWithoutAnAddressDoesNothing) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"), Paired("R", "", "L")};
  f.actions.UnpinSplit(At(), {Tab(5, "https://l/", "L")}, "L");
  EXPECT_EQ(f.store.records.size(), 2u);
  EXPECT_TRUE(f.backend.calls.empty());
}

// Both open but in no split (Mac unpinSplitPanesIntoNormalList,
// BrowserState.swift:8762-8767, puts each pane in the list): each goes to
// the end.
TEST(PinnedActionsTest, UnpinSplitOfAnUnsplitOpenPairMovesEachPane) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(
      At(), {Tab(5, "https://l/", "L"), Tab(6, "https://r/", "R")}, "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "unkeep 7 5", "tag 7 6 ",
                                      "unkeep 7 6", "toend 7 5", "toend 7 6"}));
}

TEST(PinnedActionsTest, UnpinSplitWhenTheStoreRefusesChangesNothing) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.store.succeed = false;
  f.actions.UnpinSplit(
      At(),
      {Pane(5, "https://l/", "s1", "L"), Pane(6, "https://r/", "s1", "R")},
      "L");
  EXPECT_EQ(f.store.records.size(), 2u);
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, UnpinSplitOfASingleRecordIsUnpin) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.UnpinSplit(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "toend 7 5", "unkeep 7 5"}));
}

// The records of a unit of `guids` (three or four), each named `<guid>` with
// the address https://<guid>/.
std::vector<PinRecord> Unit(const std::vector<std::string>& guids,
                            const char* layout = "vertical") {
  std::vector<PinRecord> records;
  for (const std::string& guid : guids) {
    PinRecord r = Rec(guid.c_str(), ("https://" + guid + "/").c_str());
    r.unit = guids;
    r.layout = layout;
    records.push_back(r);
  }
  return records;
}

// Every pane open in its split: one whole-unit delete, each pane loses its
// mark, the split moves to the new-tab position whole (Mac movePinnedTabOut,
// BrowserState.swift:8921-8931, unpinSplitPanesIntoNormalList :8979-9047).
TEST(PinnedActionsTest, UnpinSplitOfALiveUnitOfThreeOrFourFreesItWhole) {
  for (const std::vector<std::string>& guids :
       {std::vector<std::string>{"a", "b", "c"},
        std::vector<std::string>{"a", "b", "c", "d"}}) {
    Fixture f;
    f.store.records = Unit(guids);
    f.store.records.insert(f.store.records.begin(), Rec("A", "https://x/"));
    std::vector<TabItem> tabs = {Tab(1, "https://x/")};
    for (size_t i = 0; i < guids.size(); ++i) {
      tabs.push_back(Pane(static_cast<int>(5 + i),
                          ("https://" + guids[i] + "/").c_str(), "s1",
                          guids[i].c_str()));
    }
    f.actions.UnpinSplit(At(), tabs, "c");
    EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit a"}));
    ASSERT_EQ(f.store.records.size(), 1u);
    std::vector<std::string> expected;
    for (size_t i = 0; i < guids.size(); ++i) {
      expected.push_back("tag 7 " + std::to_string(5 + i) + " ");
      expected.push_back("unkeep 7 " + std::to_string(5 + i));
    }
    expected.push_back("toend 7 5");
    EXPECT_EQ(f.backend.calls, expected);
  }
}

// Unpin Split of a closed unit of three or four (Mac unpinClosedPinnedSplit,
// BrowserState+Split.swift:387-398): one whole-unit delete, then the saved
// addresses open as one normal split in the grid's order with the stored
// layout (openURLsAsSplit, :2383-2400: the first two form the split, each
// further one joins in order).
TEST(PinnedActionsTest, UnpinSplitOfAClosedUnitOfThreeOrFourOpensItAsASplit) {
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c"}, "horizontal");
    f.actions.UnpinSplit(At(), {Tab(1, "https://x/", "", true)}, "b");
    EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit a"}));
    EXPECT_TRUE(f.store.records.empty());
    EXPECT_EQ(
        f.backend.calls,
        (std::vector<std::string>{"open 7 https://a/", "open 7 https://b/",
                                  "split 7 9001 9000", "layout 7 s1 horizontal",
                                  "open 7 https://c/", "join 7 s1 9002 2"}));
  }
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c", "d"});
    f.actions.UnpinSplit(At(), {}, "d");
    EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit a"}));
    EXPECT_EQ(f.backend.calls,
              (std::vector<std::string>{
                  "open 7 https://a/", "open 7 https://b/", "split 7 9001 9000",
                  "open 7 https://c/", "join 7 s1 9002 2", "open 7 https://d/",
                  "join 7 s1 9003 3"}));
  }
}

// Partly open (Mac movePinnedTabOut, BrowserState.swift:8932-8940): the
// open panes do not stay beside the new split; as for a pair they close
// once the new split is there.
TEST(PinnedActionsTest, UnpinSplitOfAPartlyOpenUnitOfThreeClosesTheOpenPanes) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.actions.UnpinSplit(
      At(),
      {Pane(5, "https://a/", "s9", "a"), Pane(6, "https://b/", "s9", "b")},
      "a");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit a"}));
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{
          "tag 7 5 ", "unkeep 7 5", "tag 7 6 ", "unkeep 7 6",
          "open 7 https://a/", "open 7 https://b/", "split 7 9001 9000",
          "open 7 https://c/", "join 7 s1 9002 2", "close 7 5", "close 7 6"}));
}

// Mac needs every record's address (:389-392).
TEST(PinnedActionsTest, UnpinSplitOfAUnitOfThreeWithoutAnAddressDoesNothing) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.store.records[2].url.clear();
  f.actions.UnpinSplit(At(), {Pane(5, "https://a/", "", "a")}, "a");
  EXPECT_EQ(f.store.records.size(), 3u);
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
}

// A record that names a unit not whole in the store is no pinned tab alone:
// Unpin Split writes nothing (deleting the one pane would shrink the unit
// on every device) and says so.
TEST(PinnedActionsTest, UnpinSplitOfAUnitThatIsNotWholeWritesNothing) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.store.records.pop_back();
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&problems](const std::string& text) { problems.push_back(text); });
  f.actions.UnpinSplit(At(), {Pane(5, "https://a/", "", "a")}, "a");
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_EQ(problems.size(), 1u);
}

// A press on a unit of three or four whose panes are all open in their
// split goes to the pane the press names and opens nothing (Mac
// openPinnedSplit, BrowserState+Split.swift:1516, :1558-1562;
// PinnedSplitItem.swift:361-363).
TEST(PinnedActionsTest, PressOnALiveUnitOfThreeOnlyActivates) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.actions.Click(
      At(),
      {Pane(5, "https://a/", "s1", "a"), Pane(6, "https://b/", "s1", "b"),
       Pane(8, "https://c/", "s1", "c")},
      "b");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "activate 7 6"}));
}

// Every pane closed (Mac openPinnedSplit, :1528-1532, and
// tryRecreatePendingPinnedSplit, :1610): a bound tab for each record in the
// grid's order, then one split of them in that order with the stored
// layout; the focus on the pane pressed (the first, with none active).
TEST(PinnedActionsTest, PressOnAClosedUnitOfThreeOrFourOpensItAsItsSplit) {
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c"}, "horizontal");
    EXPECT_TRUE(f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a"));
    EXPECT_EQ(f.backend.calls,
              (std::vector<std::string>{
                  "snapshot 7", "open 7 https://a/", "tag 7 9000 a",
                  "keep 7 9000", "open 7 https://b/", "tag 7 9001 b",
                  "keep 7 9001", "open 7 https://c/", "tag 7 9002 c",
                  "keep 7 9002", "split 7 9000 9001", "layout 7 s1 horizontal",
                  "join 7 s1 9002 2"}));
    EXPECT_EQ(f.store.records.size(), 3u);
  }
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c", "d"});
    f.actions.Click(At(), {}, "a");
    EXPECT_EQ(f.backend.CountCalls("open"), 4);
    const std::vector<std::string> tail(f.backend.calls.end() - 3,
                                        f.backend.calls.end());
    EXPECT_EQ(tail,
              (std::vector<std::string>{"split 7 9000 9001", "join 7 s1 9002 2",
                                        "join 7 s1 9003 3"}));
  }
}

// The pane pressed is a later one: it has the focus once the split is made.
TEST(PinnedActionsTest, PressOnAClosedUnitFocusesALaterPanePressed) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.actions.Click(At(), {}, "c");
  const std::vector<std::string> tail(f.backend.calls.end() - 3,
                                      f.backend.calls.end());
  EXPECT_EQ(tail,
            (std::vector<std::string>{"split 7 9000 9001", "join 7 s1 9002 2",
                                      "activate 7 9002"}));
}

// The middle pane open on its own (its split dissolved when the others
// closed): only the closed records get tabs, and the split is made of all
// three in the grid's order (Mac :1508-1510, :1610); the framework orders a
// pair by strip position, so the first pane, opened after the second, is
// swapped into its slot.
TEST(PinnedActionsTest, PressOnAUnitOfThreeWithTheMiddleOpenMakesTheSplit) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.actions.Click(At(), {Tab(6, "https://b/", "b")}, "a");
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{
          "snapshot 7", "open 7 https://a/", "tag 7 9000 a", "keep 7 9000",
          "open 7 https://c/", "tag 7 9001 c", "keep 7 9001", "split 7 9000 6",
          "reverse 7 s1", "join 7 s1 9001 2"}));
}

// All but one open, still in their split (Mac :1600-1609): the closed record
// gets a tab that joins the split at the slot of its place in the unit.
TEST(PinnedActionsTest, PressOnAUnitWithOnePaneClosedPutsItBackInItsSlot) {
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c"});
    f.actions.Click(At(),
                    {Pane(5, "https://a/", "s4", "a", true),
                     Pane(8, "https://c/", "s4", "c")},
                    "a");
    EXPECT_EQ(f.backend.calls,
              (std::vector<std::string>{"snapshot 7", "open 7 https://b/",
                                        "tag 7 9000 b", "keep 7 9000",
                                        "join 7 s4 9000 1", "activate 7 5"}));
  }
  {
    Fixture f;
    f.store.records = Unit({"a", "b", "c", "d"});
    f.actions.Click(
        At(),
        {Pane(5, "https://a/", "s4", "a"), Pane(6, "https://b/", "s4", "b"),
         Pane(8, "https://d/", "s4", "d")},
        "a");
    EXPECT_EQ(f.backend.CountCalls("join 7 s4 9000 2"), 1);
    EXPECT_EQ(f.backend.CountCalls("split"), 0);
  }
}

// One pane open in the split that is left of four (two panes closed): each
// closed record joins at its own slot, in the grid's order.
TEST(PinnedActionsTest, PressOnAUnitOfFourWithTwoClosedJoinsEachAtItsSlot) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c", "d"});
  f.actions.Click(
      At(),
      {Pane(6, "https://b/", "s4", "b"), Pane(8, "https://d/", "s4", "d")},
      "b");
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{
          "snapshot 7", "open 7 https://a/", "tag 7 9000 a", "keep 7 9000",
          "open 7 https://c/", "tag 7 9001 c", "keep 7 9001",
          "join 7 s4 9000 0", "join 7 s4 9001 2", "activate 7 6"}));
}

// Every pane open but in no split (a restart that did not bring the split
// back): the split is made again of all of them (Mac :1516-1520, :1610).
TEST(PinnedActionsTest, PressOnAnOpenUnsplitUnitOfThreeMakesTheSplit) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  f.actions.Click(At(),
                  {Tab(5, "https://a/", "a"), Tab(6, "https://b/", "b"),
                   Tab(8, "https://c/", "c")},
                  "b");
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{"snapshot 7", "split 7 6 5", "join 7 s1 8 2"}));
}

// A pane that does not open (Mac :1553-1557): no split is forced.
TEST(PinnedActionsTest, APaneOfThreeThatDoesNotOpenForcesNoSplit) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c"});
  int opens = 0;
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("open ", 0) == 0 && ++opens == 3) {
      f.backend.actions_succeed = false;
    }
  };
  f.actions.Click(At(), {}, "a");
  EXPECT_EQ(f.backend.CountCalls("split"), 0);
  EXPECT_EQ(f.backend.CountCalls("join"), 0);
}

// A split that also holds a tab bound to no pinned record is an ordinary
// split (Mac isSplitMembersAllPinned, BrowserState+Split.swift:410-418, seeds
// SplitGroup.isPinned; closeSplitSavedInSidebar :890-895 acts only on a
// pinned group): Ctrl+W is left to the ordinary close of one pane.
TEST(PinnedActionsTest, CtrlWInASplitWithAnUnpinnedTabIsLeftToChromium) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(
      At(),
      {Pane(5, "https://l/", "s1", "L"), Pane(6, "https://r/", "s1", "R"),
       Pane(8, "https://f/", "s1")},
      5));
  EXPECT_TRUE(f.backend.calls.empty());
}

// Every tab of the split bound to a pinned record, of two units: Mac's
// group is pinned and closes whole.
TEST(PinnedActionsTest, CtrlWInASplitOfPinnedPanesOfTwoUnitsClosesItWhole) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  for (const PinRecord& record : Unit({"a", "b", "c"})) {
    f.store.records.push_back(record);
  }
  EXPECT_TRUE(f.actions.CloseSplitSavedInSidebar(
      At(),
      {Pane(5, "https://l/", "s1", "L"), Pane(6, "https://r/", "s1", "R"),
       Pane(8, "https://a/", "s1", "a")},
      5));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 5", "close 7 6", "close 7 8"}));
}

// Unpin Split of a closed unit of four whose split the framework refuses:
// the unit is gone, so every saved page still gets a tab.
TEST(PinnedActionsTest, UnpinSplitOfAClosedUnitWhoseSplitIsRefusedOpensAll) {
  Fixture f;
  f.store.records = Unit({"a", "b", "c", "d"});
  f.backend.splits_succeed = false;
  f.actions.UnpinSplit(At(), {}, "a");
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"remove unit a"}));
  EXPECT_EQ(f.backend.CountCalls("open 7"), 4);
  EXPECT_EQ(f.backend.CountCalls("close"), 0);
}

// OpenPagesAsSplit gives every address a tab whatever happens to the split
// (the callers may have deleted the records the addresses came from). The
// path on which everything works is pinned by
// UnpinSplitOfAClosedUnitOfThreeOrFourOpensItAsASplit.
const std::vector<std::string> kFour = {"https://a/", "https://b/",
                                        "https://c/", "https://d/"};

TEST(OpenPagesAsSplitTest, ARefusedSplitStillOpensEveryAddress) {
  FakeTabBackend backend;
  backend.splits_succeed = false;
  EXPECT_EQ(OpenPagesAsSplit(backend, 7, kFour, false), "");
  EXPECT_EQ(backend.calls,
            (std::vector<std::string>{"open 7 https://a/", "open 7 https://b/",
                                      "split 7 9001 9000", "open 7 https://c/",
                                      "open 7 https://d/"}));
}

TEST(OpenPagesAsSplitTest, ARefusedJoinStillOpensEveryAddress) {
  FakeTabBackend backend;
  backend.joins_succeed = false;
  EXPECT_EQ(OpenPagesAsSplit(backend, 7, kFour, true), "");
  EXPECT_EQ(backend.calls,
            (std::vector<std::string>{
                "open 7 https://a/", "open 7 https://b/", "split 7 9001 9000",
                "layout 7 s1 horizontal", "open 7 https://c/",
                "join 7 s1 9002 2", "open 7 https://d/"}));
}

TEST(OpenPagesAsSplitTest, AnAddressThatDoesNotOpenGoesOnWithTheNext) {
  FakeTabBackend backend;
  int opens = 0;
  backend.on_call = [&](const std::string& call) {
    if (call.rfind("open ", 0) == 0) {
      backend.opens_succeed = ++opens != 2;
    }
  };
  EXPECT_EQ(OpenPagesAsSplit(backend, 7, kFour, false), "");
  EXPECT_EQ(backend.CountCalls("open 7"), 4);
  EXPECT_EQ(backend.CountCalls("split"), 0);
}

// Mac closeSplitSavedInSidebar for every pane count: Ctrl+W in a pane of a
// pinned split of three or four closes every pane; the unit stays.
TEST(PinnedActionsTest, CtrlWInAPaneOfAPinnedSplitOfThreeOrFourClosesAll) {
  for (const std::vector<std::string>& guids :
       {std::vector<std::string>{"a", "b", "c"},
        std::vector<std::string>{"a", "b", "c", "d"}}) {
    Fixture f;
    f.store.records = Unit(guids);
    std::vector<TabItem> tabs = {Tab(1, "https://x/")};
    std::vector<std::string> expected;
    for (size_t i = 0; i < guids.size(); ++i) {
      tabs.push_back(Pane(static_cast<int>(5 + i),
                          ("https://" + guids[i] + "/").c_str(), "s1",
                          guids[i].c_str()));
      expected.push_back("close 7 " + std::to_string(5 + i));
    }
    EXPECT_TRUE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 6));
    EXPECT_EQ(f.backend.calls, expected);
    EXPECT_EQ(f.store.records.size(), guids.size());
    EXPECT_TRUE(f.store.calls.empty());
  }
}

// Mac closeSplitSavedInSidebar (BrowserState+Split.swift:891-896): Ctrl+W in
// a pane of a pinned split closes every pane; the records stay.
TEST(PinnedActionsTest, CtrlWInAPaneOfAPinnedSplitClosesEveryPane) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  TabItem right = Pane(6, "https://r/", "s1", "R");
  right.active = true;
  EXPECT_TRUE(f.actions.CloseSplitSavedInSidebar(
      At(), {Tab(1, "https://x/"), Pane(5, "https://l/", "s1", "L"), right},
      6));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"close 7 5", "close 7 6"}));
  EXPECT_EQ(f.store.records.size(), 2u);
}

TEST(PinnedActionsTest, CtrlWElsewhereIsLeftToChromium) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  // An ordinary split, a lone pinned tab, a lone tab, a tab not listed.
  const std::vector<TabItem> tabs = {
      Pane(5, "https://l/", "s1"), Pane(6, "https://r/", "s1"),
      Tab(7, "https://a/", "A"), Tab(8, "https://x/")};
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 5));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 7));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 8));
  EXPECT_FALSE(f.actions.CloseSplitSavedInSidebar(At(), tabs, 9));
  EXPECT_TRUE(f.backend.calls.empty());
}

// A press on a pinned split's cell (Mac
// handleSplitCellClicked, PinnedTabViewController.swift:1095-1106, and
// openPinnedSplit, BrowserState+Split.swift:1488-1522): each closed record
// gets a tab bound to it, and the two become one split in the records'
// order with the stored layout (tryRecreatePendingPinnedSplit, :1580-1596);
// the pane the press named (the active one, else the first: PinnedSplitItem
// .swift:352-354) has the focus.
TEST(PinnedActionsTest, PressOnAClosedPinnedSplitOpensBothAsOneSplit) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  EXPECT_TRUE(f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "L"));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://l/",
                                      "tag 7 9000 L", "keep 7 9000",
                                      "open 7 https://r/", "tag 7 9001 R",
                                      "keep 7 9001", "split 7 9000 9001"}));
  EXPECT_EQ(f.store.records.size(), 2u);
}

TEST(PinnedActionsTest, PressOnAClosedStackedPinnedSplitKeepsItsLayout) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R", "horizontal"),
                     Paired("R", "https://r/", "L", "horizontal")};
  f.actions.Click(At(), {}, "L");
  EXPECT_EQ(f.backend.CountCalls("split 7 9000 9001"), 1);
  EXPECT_EQ(f.backend.calls.back(), "layout 7 s1 horizontal");
}

TEST(PinnedActionsTest, PressOnAClosedPinnedSplitFocusesThePanePressed) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.Click(At(), {}, "R");
  // The records' order still: the left pane opens first.
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://l/",
                                      "tag 7 9000 L", "keep 7 9000",
                                      "open 7 https://r/", "tag 7 9001 R",
                                      "keep 7 9001", "split 7 9001 9000"}));
}

// Half open (Mac :1504-1521): only the closed record gets a tab, then the two
// are made one split.
TEST(PinnedActionsTest, PressOnAHalfOpenPinnedSplitOpensOnlyTheClosedPane) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.Click(At(), {Tab(5, "https://l/", "L"), Tab(1, "https://x/")}, "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://r/",
                                      "tag 7 9000 R", "keep 7 9000",
                                      "split 7 5 9000"}));
}

// The framework orders a split's panes by their strip position: a first
// pane that opens after the second is swapped into its slot.
TEST(PinnedActionsTest, PressOnAPairWhoseFirstPaneIsClosedKeepsTheOrder) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.Click(At(), {Tab(6, "https://r/", "R", true)}, "R");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://l/",
                                      "tag 7 9000 L", "keep 7 9000",
                                      "split 7 6 9000", "reverse 7 s1"}));
}

// Both open but in no split (Mac :1500-1505, :1595): the split is made again.
TEST(PinnedActionsTest, PressOnABothOpenUnsplitPairMakesTheSplit) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R", "horizontal"),
                     Paired("R", "https://r/", "L", "horizontal")};
  f.actions.Click(At(), {Tab(5, "https://l/", "L"), Tab(6, "https://r/", "R")},
                  "R");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "split 7 6 5",
                                      "layout 7 s1 horizontal"}));
}

// In their split already (Mac :1532-1536): the press only activates.
TEST(PinnedActionsTest, PressOnALivePinnedSplitOnlyActivates) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.Click(
      At(),
      {Pane(5, "https://l/", "s1", "L"), Pane(6, "https://r/", "s1", "R")},
      "R");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "activate 7 6"}));
}

// A second press before the window's list has heard of the first one's tabs
// (Mac's in-flight guard, :1548-1557): the framework's strip already holds
// the bound split, so nothing new opens.
TEST(PinnedActionsTest, ASecondPressBeforeTheListCatchesUpOpensNothing) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.backend.windows[7].items = {Pane(9000, "https://l/", "s1", "L"),
                                Pane(9001, "https://r/", "s1", "R")};
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "activate 7 9000"}));
}

// A pane whose tab does not open (Mac gives up, :1540-1543): no split is
// forced; the tab that did open stays bound to its record (the cell reads
// half open) and nothing is hidden.
TEST(PinnedActionsTest, APaneThatDoesNotOpenForcesNoSplit) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  int opens = 0;
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("open ", 0) == 0 && ++opens == 2) {
      f.backend.actions_succeed = false;
    }
  };
  f.actions.Click(At(), {}, "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://l/",
                                      "tag 7 9000 L", "keep 7 9000",
                                      "open 7 https://r/"}));
  EXPECT_TRUE(f.actions.Binding(7, {Tab(9000, "https://l/", "L")}).empty());
}

// The open pane is in a split with another tab (Chromium's "Open Link in
// Split View" on its page): Mac adds the other pane to that split at the
// slot of its place in the unit (BrowserState+Split.swift:1600-1609), the
// same path as for a wider unit. The pane pressed is shown.
TEST(PinnedActionsTest, APressWhoseOpenPaneIsInAnotherSplitJoinsThatSplit) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.Click(
      At(), {Pane(5, "https://l/", "s9", "L"), Pane(8, "https://y/", "s9")},
      "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"snapshot 7", "open 7 https://r/",
                                      "tag 7 9000 R", "keep 7 9000",
                                      "join 7 s9 9000 1", "activate 7 5"}));
}

// A split the framework refuses: the pane pressed is still the one shown.
TEST(PinnedActionsTest, APressWhoseSplitIsRefusedShowsThePanePressed) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("split ", 0) == 0) {
      f.backend.actions_succeed = false;
    }
  };
  f.actions.Click(At(), {}, "L");
  EXPECT_EQ(f.backend.calls.back(), "activate 7 9000");
}

// The partner record went before the press (the core clears the link with
// it, and a record that names one not naming it back is no pair): a single
// pinned tab's press.
TEST(PinnedActionsTest, APressOnARecordWhosePartnerIsGoneIsASinglePress) {
  Fixture f;
  f.store.records = {Paired("L", "https://l/", "R")};
  f.actions.Click(At(), {}, "L");
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "X")};
  f.actions.Click(At(), {}, "L");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"open 7 https://l/", "tag 7 9000 L",
                                      "keep 7 9000", "open 7 https://l/",
                                      "tag 7 9001 L", "keep 7 9001"}));
}

TEST(PinnedActionsTest, UnpinOfAnOpenCellDeletesTheRecordAndFreesTheTab) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "toend 7 5", "unkeep 7 5"}));
}

TEST(PinnedActionsTest, UnpinOfAClosedCellOpensItsUrlInTheBackground) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(1, "https://x/", "", true)}, "A");
  EXPECT_TRUE(f.store.records.empty());
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"background 7 https://a/ 1"}));
}

TEST(PinnedActionsTest, UnpinOfAClosedCellAppendsAfterTheLastTab) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(1, "https://x/", "", true), Tab(2, "https://y/")},
                  "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"background 7 https://a/ 2"}));
}

TEST(PinnedActionsTest, UnpinOfAClosedCellFallsBackToOpenAndReselect) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.backend.background_succeeds = false;
  f.actions.Unpin(At(), {Tab(1, "https://x/", "", true)}, "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"background 7 https://a/ 1",
                                      "open 7 https://a/", "activate 7 1"}));
}

TEST(PinnedActionsTest, UnpinWhenTheStoreRefusesChangesNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.succeed = false;
  f.actions.Unpin(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, ReturnToSavedNavigatesTheBoundTabInPlace) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ReturnToSaved(At(), {Tab(5, "https://other/", "A")}, "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://a/"}));
}

TEST(PinnedActionsTest, ReturnToSavedDoesNothingWhileThePageIsTheSavedOne) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  // Mac areEquivalentForOriginNavigation: www. and a root slash do not count.
  f.actions.ReturnToSaved(At(), {Tab(5, "https://www.a", "A")}, "A");
  EXPECT_TRUE(f.backend.calls.empty());
}

TEST(PinnedActionsTest, ReturnToSavedGoesBackFromAFragmentOrAPath) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ReturnToSaved(At(), {Tab(5, "https://a/#top", "A")}, "A");
  f.actions.ReturnToSaved(At(), {Tab(5, "https://a/x/", "A")}, "A");
  EXPECT_EQ(f.backend.CountCalls("inplace 7 5 https://a/"), 2);
}

// The data core keeps a pin's URL in its stored form (DC
// crates/phi-core/src/url_input.rs parse); the tab shows Chromium's text.
// The same page is not "left its saved URL" (Mac's comparison sees the
// address the app normalized, BrowserState.swift:1465-1471).
constexpr char kDataPage[] = "data:text/html,<h1>phi</h1>";
constexpr char kDataPageStored[] = "data:text/html,%3Ch1%3Ephi%3C/h1%3E";

TEST(PinnedActionsTest, ReturnToSavedDoesNothingForThePageInItsStoredForm) {
  Fixture f;
  f.store.records = {Rec("A", kDataPageStored)};
  f.actions.ReturnToSaved(At(), {Tab(5, kDataPage, "A")}, "A");
  EXPECT_TRUE(f.backend.calls.empty());
  f.actions.ReturnToSaved(At(), {Tab(5, "data:text/html,<b>x</b>", "A")}, "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{std::string("inplace 7 5 ") +
                                      kDataPageStored}));
}

TEST(PinnedActionsTest, ReplaceIsNotOfferedForThePageInItsStoredForm) {
  PinCell cell;
  cell.record = Rec("A", kDataPageStored);
  cell.tab = 5;
  cell.tab_url = kDataPage;
  EXPECT_FALSE(PinnedActions::CanReplaceSavedUrl(cell));
  cell.tab_url = "data:text/html,<b>x</b>";
  EXPECT_TRUE(PinnedActions::CanReplaceSavedUrl(cell));
}

// Guard: the old store keeps the raw text; its record still is the
// saved page.
TEST(PinnedActionsTest, ThePageTheStoreKeepsRawIsTheSavedOne) {
  Fixture f;
  f.store.records = {Rec("A", kDataPage)};
  f.actions.ReturnToSaved(At(), {Tab(5, kDataPage, "A")}, "A");
  EXPECT_TRUE(f.backend.calls.empty());
  PinCell cell;
  cell.record = Rec("A", kDataPage);
  cell.tab = 5;
  cell.tab_url = kDataPage;
  EXPECT_FALSE(PinnedActions::CanReplaceSavedUrl(cell));
}

TEST(PinnedActionsTest, ReturnToSavedOfAClosedCellDoesNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ReturnToSaved(At(), {}, "A");
  EXPECT_TRUE(f.backend.calls.empty());
}

// The editor's Save (Mac applyPinnedTabEdit,
// Tab+Sidebar.swift:755-789).
TEST(PinnedActionsTest, EditWritesTitleAndUrlAndLoadsTheOpenTabInPlace) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  // Open on another page: it goes back to the saved address (:785-787).
  EXPECT_TRUE(f.actions.Edit(At(), {Tab(5, "https://a/next", "A")}, "A", "Mail",
                             "example.com/c"));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{"pin A https://example.com/c Mail"}));
  EXPECT_EQ(f.store.records[0].url, "https://example.com/c");
  EXPECT_EQ(f.store.records[0].title, "Mail");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://example.com/c"}));
}

// Mac loads the saved address whether or not it changed (:785-787).
TEST(PinnedActionsTest, EditLoadsTheOpenTabAlsoWhenOnlyTheTitleChanged) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  EXPECT_TRUE(f.actions.Edit(At(), {Tab(5, "https://a/", "A")}, "A", "Mail",
                             "https://a/"));
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://a/"}));
}

TEST(PinnedActionsTest, EditOfAClosedCellOpensNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  // A tab of another record is not this one's.
  EXPECT_TRUE(f.actions.Edit(At(), {Tab(5, "https://b/", "B")}, "A", "Mail",
                             "https://c/"));
  EXPECT_EQ(f.store.records[0].url, "https://c/");
  EXPECT_TRUE(f.backend.calls.empty());
}

// What the editor shows as phi:// (CopyLinkText, Mac EV:393-399) is stored
// and loaded in the framework's chrome:// form.
TEST(PinnedActionsTest, EditStoresAPhiPageInTheFrameworksForm) {
  Fixture f;
  f.store.records = {Rec("A", "chrome://version/")};
  EXPECT_TRUE(f.actions.Edit(At(), {Tab(5, "chrome://version/", "A")}, "A",
                             "Version", "phi://version/"));
  EXPECT_EQ(f.store.records[0].url, "chrome://version/");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 chrome://version/"}));
}

// What cannot be a URL writes nothing (Mac :766-768), and says so once.
TEST(PinnedActionsTest, EditWithAnAddressThatIsNoUrlWritesNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& problem) { problems.push_back(problem); });
  EXPECT_FALSE(f.actions.Edit(At(), {Tab(5, "https://a/", "A")}, "A", "Mail",
                              "two words"));
  EXPECT_FALSE(
      f.actions.Edit(At(), {Tab(5, "https://a/", "A")}, "A", "Mail", " "));
  EXPECT_TRUE(f.store.calls.empty());
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_EQ(problems.size(), 2u);
}

TEST(PinnedActionsTest, AnEditTheStoreRefusesLoadsNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.succeed = false;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& problem) { problems.push_back(problem); });
  EXPECT_FALSE(f.actions.Edit(At(), {Tab(5, "https://a/x", "A")}, "A", "Mail",
                              "https://c/"));
  EXPECT_EQ(f.store.records[0].url, "https://a/");
  EXPECT_TRUE(f.backend.calls.empty());
  EXPECT_EQ(problems.size(), 1u);
}

// The scope changed while the editor was open: Save acts on the record's
// copy (Mac :759-761 resolves the guid at Save); none: nothing is written.
TEST(PinnedActionsTest, EditResolvesTheRecordAtSave) {
  Fixture f;
  f.store.records = {Rec("B", "https://a/")};
  f.store.resolves = {{"A", "B"}};
  EXPECT_TRUE(f.actions.Edit(At(), {Tab(5, "https://a/x", "B")}, "A", "Mail",
                             "https://c/"));
  EXPECT_EQ(f.store.records[0].url, "https://c/");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"inplace 7 5 https://c/"}));
  EXPECT_FALSE(f.actions.Edit(At(), {}, "Z", "Mail", "https://d/"));
  EXPECT_EQ(f.store.calls.size(), 1u);
}

TEST(PinnedActionsTest, ReplaceSavedUrlWritesTheTabsCurrentUrl) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ReplaceSavedUrl(At(), {Tab(5, "https://a/page", "A")}, "A");
  EXPECT_EQ(f.store.records[0].url, "https://a/page");
}

TEST(PinnedActionsTest, ReplaceSavedUrlNeedsAnOpenCellThatLeftTheSavedUrl) {
  PinCell cell;
  cell.record = Rec("A", "https://a/");
  EXPECT_FALSE(PinnedActions::CanReplaceSavedUrl(cell));  // Not open.
  cell.tab = 5;
  cell.tab_url = "https://a/";
  EXPECT_FALSE(PinnedActions::CanReplaceSavedUrl(cell));  // Same URL.
  cell.tab_url = "https://a/next";
  EXPECT_TRUE(PinnedActions::CanReplaceSavedUrl(cell));
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ReplaceSavedUrl(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_TRUE(f.store.calls.empty());  // Nothing written for the same URL.
}

TEST(PinnedActionsTest, ChangeIconWritesTheValue) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.ChangeIcon("A", "phi:star");
  EXPECT_EQ(f.store.records[0].icon, "phi:star");
  f.actions.ChangeIcon("A", "default");
  EXPECT_EQ(f.store.records[0].icon, "");
}

TEST(PinnedActionsTest, OrphanMarksAreCleared) {
  Fixture f;
  const PinnedView view = f.actions.View(
      At(), {Tab(1, "https://x/", "GONE"), Tab(2, "https://y/")});
  f.actions.ClearOrphans(At(), view);
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"tag 7 1 "}));
}

TEST(PinnedActionsTest, KeepLoadedIsSetOncePerBoundTab) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  const std::vector<TabItem> tabs = {Tab(5, "https://a/", "A")};
  PinnedView view = f.actions.View(At(), tabs);
  f.actions.KeepLoaded(At(), view);
  f.actions.KeepLoaded(At(), view);
  EXPECT_EQ(f.backend.CountCalls("keep"), 1);
}

// --- The cell's own icon (stored, then fetched by URL) ----------------------

TEST(PinnedIconTest, ARecordWithAStoredFaviconShowsItWithoutAFetch) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  const PinnedView view = f.actions.View(At(), {});
  EXPECT_NE(view.cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);
  const FaviconBitmap* served = f.actions.IconOf("A");
  ASSERT_NE(served, nullptr);
  EXPECT_EQ(served->bgra, SolidFavicon(16, 16, 10).bgra);
}

TEST(PinnedIconTest, WithoutAStoredOneTheFaviconIsFetchedByUrl) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.backend.url_favicons["https://a/"] = SolidFavicon(32, 32, 50);
  const PinnedView view = f.actions.View(At(), {});
  EXPECT_NE(view.cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl 7 https://a/"), 1);
  f.actions.View(At(), {});  // Remembered: no second fetch.
  EXPECT_EQ(f.backend.CountCalls("favurl"), 1);
}

TEST(PinnedIconTest, AnOpenCellWithALiveFaviconNeedsNoStoredOne) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  const PinnedView view = f.actions.View(At(), {open});
  EXPECT_EQ(view.cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);
}

TEST(PinnedIconTest, ACustomIconNeedsNoFavicon) {
  Fixture f;
  PinRecord r = Rec("A", "https://a/");
  r.icon = "phi:phi-icon-mail";
  f.store.records = {r};
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);
}

// A catalog emoji is a chosen icon like a Phi icon (no favicon asked); a
// value that only starts with the prefix is not one, the site's icon is
// still looked up.
TEST(PinnedIconTest, ACatalogEmojiNeedsNoFavicon) {
  Fixture f;
  PinRecord r = Rec("A", "https://a/");
  r.icon = "emoji:1F680";
  f.store.records = {r};
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);
}

TEST(PinnedIconTest, AValueThatOnlyStartsLikeAnIconIsNotACustomIcon) {
  for (const char* icon : {"emoji:2764", "emoji:", "emoji:1f680", "phi:star",
                           "phi:phi-icon-", "x:y"}) {
    Fixture f;
    PinRecord r = Rec("A", "https://a/");
    r.icon = icon;
    f.store.records = {r};
    f.actions.View(At(), {});
    EXPECT_GE(f.backend.CountCalls("favurl"), 1) << icon;
  }
}

TEST(PinnedIconTest, TheOpenPagesFaviconIsKeptInTheRecordOnce) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  const PinnedView view = f.actions.View(At(), {open});
  f.actions.SaveFavicons(At(), view);
  f.actions.SaveFavicons(At(), view);
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 70).bgra);
  EXPECT_EQ(std::count(f.store.calls.begin(), f.store.calls.end(), "favicon A"),
            1);
  // A newer revision is kept again.
  open.favicon = 5;
  f.backend.favicons[5] = SolidFavicon(16, 16, 71);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 71).bgra);
}

TEST(PinnedIconTest, APageThatLeftTheSavedUrlDoesNotReplaceTheIcon) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem away = Tab(5, "https://other.example/", "A");
  away.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {away}));
  EXPECT_TRUE(f.store.favicons.empty());
}

// The saved page in its stored form keeps its icon up to date (Mac
// Tab.swift:629-642 writes while the page is the saved one).
TEST(PinnedIconTest, ThePageInItsStoredFormKeepsItsIcon) {
  Fixture f;
  f.store.records = {Rec("A", kDataPageStored)};
  TabItem open = Tab(5, kDataPage, "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 70).bgra);
}

PinnedActions::Where AtInstance(int64_t instance) {
  PinnedActions::Where w = At();
  w.instance = instance;
  return w;
}

int Writes(const FakePinStore& store, const std::string& guid) {
  return static_cast<int>(
      std::count(store.calls.begin(), store.calls.end(), "favicon " + guid));
}

TEST(PinnedIconTest, EachRecordServesItsOwnPixelsUnderItsOwnRevision) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.store.favicons["B"] = SolidFavicon(16, 16, 90);
  const PinnedView view = f.actions.View(At(), {});
  EXPECT_NE(view.cells[0].stored, view.cells[1].stored);
  EXPECT_EQ(f.actions.IconOf("A")->bgra, SolidFavicon(16, 16, 10).bgra);
  EXPECT_EQ(f.actions.IconOf("B")->bgra, SolidFavicon(16, 16, 90).bgra);
  EXPECT_EQ(f.actions.IconRevision("A"), view.cells[0].stored);
  EXPECT_EQ(f.actions.IconRevision("B"), view.cells[1].stored);
  // The same pixels keep their revision from one send to the next.
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, view.cells[0].stored);
}

TEST(PinnedIconTest, ANewIconPixelForPixelIsANewRevision) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 10);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  const uint32_t first = f.actions.View(At(), {}).cells[0].stored;
  open.favicon = 5;
  f.backend.favicons[5] = SolidFavicon(16, 16, 11);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  const PinnedView view = f.actions.View(At(), {});
  EXPECT_NE(first, 0u);
  EXPECT_NE(view.cells[0].stored, first);
  EXPECT_EQ(f.actions.IconOf("A")->bgra, SolidFavicon(16, 16, 11).bgra);
}

// Finding 1: an ask is made once; ordinary sends do not repeat it.
TEST(PinnedIconTest, OrdinarySendsBeforeTheReadyEventDoNotSpendTheAsk) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  for (int i = 0; i < 8; ++i) {
    EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, 0u);
  }
  EXPECT_EQ(f.backend.CountCalls("favurl"), 1);
  // The fetch lands: the next ask finds it.
  f.backend.url_favicons["https://a/"] = SolidFavicon(16, 16, 50);
  f.actions.OnFaviconReady();
  EXPECT_NE(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 2);
}

// An ask is made once per event, never per send, and there is no lifetime
// budget to be spent by events that bring nothing: the framework answers a
// URL it has no icon for from its own cache, without asking the service
// again (phi_framework_impl.cc FaviconForUrlBgra), and a ready only comes with
// a hit.
TEST(PinnedIconTest, EachEventAsksOnceAndSendsInBetweenAskNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  for (int i = 0; i < 10; ++i) {
    f.actions.View(At(), {});
    f.actions.View(At(), {});
    f.actions.OnFaviconReady();
  }
  EXPECT_EQ(f.backend.CountCalls("favurl"), 10);
}

TEST(PinnedIconTest, ManyBulkChangesBeforeTheRealReadyDoNotLoseTheIcon) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.View(At(), {});
  // Titles and loading states change: bulk events, no icon yet.
  for (int i = 0; i < 12; ++i) {
    f.actions.OnFaviconReady();
    f.actions.View(At(), {});
  }
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, 0u);
  // The history fetch lands, and the real ready comes.
  f.backend.url_favicons["https://a/"] = SolidFavicon(16, 16, 50);
  f.actions.OnFaviconReady();
  EXPECT_NE(f.actions.View(At(), {}).cells[0].stored, 0u);
}

// Finding 2 and 11: two Browsers with the record open write once each change.
TEST(PinnedIconTest, TwoBrowsersWithTheRecordOpenDoNotWriteOnEverySend) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem in7 = Tab(5, "https://a/", "A");
  in7.favicon = 4;
  TabItem in8 = Tab(5, "https://a/", "A");  // Another Browser, same tab id.
  in8.favicon = 9;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  for (int i = 0; i < 4; ++i) {
    f.actions.SaveFavicons(AtInstance(7), f.actions.View(AtInstance(7), {in7}));
    f.actions.SaveFavicons(AtInstance(8), f.actions.View(AtInstance(8), {in8}));
  }
  EXPECT_EQ(Writes(f.store, "A"), 1);  // Same pixels in both: written once.
}

TEST(PinnedIconTest, TwoBrowsersWithDifferentPixelsWriteEachOnce) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem in7 = Tab(5, "https://a/", "A");
  in7.favicon = 4;
  TabItem in8 = Tab(5, "https://a/", "A");
  in8.favicon = 9;
  for (int i = 0; i < 4; ++i) {
    f.backend.favicons[5] = SolidFavicon(16, 16, 70);
    f.actions.SaveFavicons(AtInstance(7), f.actions.View(AtInstance(7), {in7}));
    f.backend.favicons[5] = SolidFavicon(16, 16, 80);
    f.actions.SaveFavicons(AtInstance(8), f.actions.View(AtInstance(8), {in8}));
  }
  EXPECT_EQ(Writes(f.store, "A"), 2);
}

// Finding 3: a store that refuses is asked again.
TEST(PinnedIconTest, AFailedWriteIsRetriedOnTheNextSend) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  f.store.succeed = false;
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  f.store.succeed = true;
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  EXPECT_EQ(Writes(f.store, "A"), 2);  // The refused one and the retry.
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 70).bgra);
}

// Finding 4: Mac writes when a favicon arrives for the saved URL
// (Tab.swift:629-642), not when the URL comes back.
TEST(PinnedIconTest, ComingBackToTheSavedUrlDoesNotKeepTheOtherPagesIcon) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  TabItem tab = Tab(5, "https://a/", "A");
  tab.favicon = 4;
  f.actions.SaveFavicons(At(), f.actions.View(At(), {tab}));
  ASSERT_EQ(Writes(f.store, "A"), 1);
  // Away: the other page's favicon arrives (new revision), not the saved URL.
  tab.url = "https://other.example/";
  tab.favicon = 5;
  f.backend.favicons[5] = SolidFavicon(16, 16, 99);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {tab}));
  // Back on the saved URL before its favicon has arrived: still the other
  // page's pixels and revision.
  tab.url = "https://a/";
  f.actions.SaveFavicons(At(), f.actions.View(At(), {tab}));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 70).bgra);
  // The saved page's own favicon arrives.
  tab.favicon = 6;
  f.backend.favicons[5] = SolidFavicon(16, 16, 71);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {tab}));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 71).bgra);
}

// --- A closed row's stored icon, refreshed from the favicon database ---------
// Mac shows the stored copy, then always asks the database and takes an answer
// that differs (FaviconDataProvider.swift:139-197,
// PinnedTabItem.swift:648-663).

TEST(StoredIconRefreshTest, AClosedCellShowsTheDatabasesIconWhenItDiffers) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  const uint32_t stored = f.actions.View(At(), {}).cells[0].stored;
  EXPECT_NE(stored, 0u);  // The stored copy first.
  EXPECT_EQ(f.backend.CountCalls("dbfav 7 https://a/"), 1);
  EXPECT_TRUE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_NE(f.actions.View(At(), {}).cells[0].stored, stored);
  EXPECT_EQ(f.actions.IconOf("A")->bgra, SolidFavicon(32, 32, 50).bgra);
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);   // Not per send.
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);  // Nothing is downloaded.
}

TEST(StoredIconRefreshTest, AMissKeepsTheStoredCopyAndIsNotAskedAgain) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  const uint32_t stored = f.actions.View(At(), {}).cells[0].stored;
  ASSERT_EQ(f.backend.CountCalls("dbfav"), 1);
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, FaviconBitmap()));
  f.actions.OnFaviconReady();
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, stored);
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 0);
  EXPECT_EQ(Writes(f.store, "A"), 0);
}

// Mac updateTabFavicon after the show (FaviconDataProvider.swift:139-197).
TEST(StoredIconRefreshTest, AnAnswerThatDiffersIsWrittenToTheRecord) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(32, 32, 50).bgra);
  EXPECT_EQ(Writes(f.store, "A"), 1);
}

TEST(StoredIconRefreshTest, TheSamePixelsChangeNothing) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(32, 32, 10);
  const uint32_t stored = f.actions.View(At(), {}).cells[0].stored;
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 10)));
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, stored);
  EXPECT_EQ(Writes(f.store, "A"), 0);
}

// The record moves to another address and back: each address is asked for,
// the record is written once in a run.
TEST(StoredIconRefreshTest, ARecordIsWrittenOnceInARun) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50));
  f.store.records = {Rec("A", "https://b/")};
  f.actions.View(At(), {});
  ASSERT_EQ(f.backend.CountCalls("dbfav"), 2);
  EXPECT_TRUE(f.actions.OnStoredFavicon(2, SolidFavicon(32, 32, 60)));
  EXPECT_EQ(f.actions.IconOf("A")->bgra, SolidFavicon(32, 32, 60).bgra);
  EXPECT_EQ(Writes(f.store, "A"), 1);
}

// Mac does not try a refused write again; the row shows the answer.
TEST(StoredIconRefreshTest, ARefusedWriteStillShowsTheAnswer) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.store.succeed = false;
  f.actions.View(At(), {});
  EXPECT_TRUE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(f.actions.IconOf("A")->bgra, SolidFavicon(32, 32, 50).bgra);
  f.actions.View(At(), {});
  EXPECT_EQ(Writes(f.store, "A"), 1);
}

// Mac asks for a row with no stored icon too, and keeps what comes.
TEST(StoredIconRefreshTest, ARowWithoutAStoredIconKeepsTheAnswer) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  EXPECT_EQ(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_TRUE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_NE(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(32, 32, 50).bgra);
}

// Mac allowsProfileScopedFaviconPersistence (Tab.swift:681, :1179): a pin every
// profile shares is no one profile's to look up.
TEST(StoredIconRefreshTest, APinOfTheWholeAppIsNotAskedFor) {
  Fixture f;
  f.store.scope = PinnedTabScope::kApp;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  EXPECT_NE(f.actions.View(At(), {}).cells[0].stored, 0u);
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 0);
}

TEST(StoredIconRefreshTest, AnOpenRowIsNotAskedFor) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  TabItem open = Tab(5, "https://a/", "A");  // No favicon yet: still open.
  f.actions.View(At(), {open});
  open.favicon = 4;
  f.actions.View(At(), {open});
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 0);
}

// The answer comes after the row opened and its page's own icon was kept.
TEST(StoredIconRefreshTest, TheOpenPagesIconWinsOverALateAnswer) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(32, 32, 70);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(32, 32, 70).bgra);
  // Closed again: the copy just kept is this run's, nothing is asked.
  f.actions.View(At(), {});
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);
}

// Mac cancels the load when the row is set up again (PinnedTabItem
// .setupFavicon). Opened, and away from the saved page: nothing is kept, but
// the question is void; closed again, the row asks anew.
TEST(StoredIconRefreshTest, AnAnswerAfterTheRowOpenedIsDropped) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  TabItem away = Tab(5, "https://elsewhere/", "A");
  away.favicon = 4;
  f.actions.View(At(), {away});
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(Writes(f.store, "A"), 0);
  f.actions.View(At(), {});
  ASSERT_EQ(f.backend.CountCalls("dbfav"), 2);
  EXPECT_TRUE(f.actions.OnStoredFavicon(2, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(Writes(f.store, "A"), 1);
}

// The record is open in another Browser, away from the saved page: the row
// that is not open here still gets its answer.
TEST(StoredIconRefreshTest, ARowOpenInAnotherBrowserDoesNotVoidTheAnswer) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(AtInstance(7), {});
  TabItem away = Tab(5, "https://elsewhere/", "A");
  away.favicon = 4;
  f.actions.View(AtInstance(8), {away});
  EXPECT_TRUE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);
}

TEST(StoredIconRefreshTest, AnAnswerAfterTheScopeBecameTheWholeAppIsDropped) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.store.scope = PinnedTabScope::kApp;
  f.actions.View(At(), {});
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(Writes(f.store, "A"), 0);
}

TEST(StoredIconRefreshTest, AnAnswerForAnotherAddressOrAGoneRowIsDropped) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.store.favicons["B"] = SolidFavicon(16, 16, 20);
  f.actions.View(At(), {});  // Requests 1 and 2.
  f.store.records = {Rec("A", "https://moved/")};
  f.actions.View(At(), {});
  EXPECT_FALSE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_FALSE(f.actions.OnStoredFavicon(2, SolidFavicon(32, 32, 50)));
  EXPECT_FALSE(f.actions.OnStoredFavicon(0, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(Writes(f.store, "A") + Writes(f.store, "B"), 0);
}

// Nothing was asked (0): no answer will come, and no send asks again.
TEST(StoredIconRefreshTest, ARefusedAskIsNotRepeatedOnEverySend) {
  Fixture f;
  f.backend.answers_stored_favicons = false;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.actions.View(At(), {});
  EXPECT_EQ(f.backend.CountCalls("dbfav"), 1);
  EXPECT_FALSE(f.actions.OnStoredFavicon(0, SolidFavicon(32, 32, 50)));
}

// The store's notice sends the views from inside the write, without the row.
TEST(StoredIconRefreshTest, AWriteThatSendsTheViewsAgainIsSafe) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.store.on_favicon_written = [&f] {
    f.store.records.clear();
    f.actions.View(At(), {});
  };
  EXPECT_TRUE(f.actions.OnStoredFavicon(1, SolidFavicon(32, 32, 50)));
  EXPECT_EQ(f.actions.IconOf("A"), nullptr);
}

// Finding 5: the record deleted while open in another Browser.
TEST(PinnedActionsTest, UnpinElsewhereFreesTheTabsOfOtherBrowsersWhole) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  const std::vector<TabItem> in7 = {Tab(5, "https://a/", "A")};
  const std::vector<TabItem> in8 = {Tab(6, "https://a/", "A")};
  f.actions.KeepLoaded(AtInstance(7), f.actions.View(AtInstance(7), in7));
  f.actions.KeepLoaded(AtInstance(8), f.actions.View(AtInstance(8), in8));
  f.actions.Unpin(AtInstance(7), in7, "A");
  f.backend.calls.clear();
  const PinnedView view = f.actions.View(AtInstance(8), in8);
  f.actions.ClearOrphans(AtInstance(8), view);
  f.actions.KeepLoaded(AtInstance(8), view);
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 8 6 ", "toend 8 6", "unkeep 8 6"}));
}

TEST(PinnedActionsTest, AStaleMarkAtStartupIsClearedWithoutMovingTheTab) {
  Fixture f;  // Nothing was bound in this run: Mac does not reorder these.
  const PinnedView view = f.actions.View(At(), {Tab(1, "https://x/", "GONE")});
  f.actions.ClearOrphans(At(), view);
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{"tag 7 1 "}));
}

// Finding 6: nothing is kept for a deleted record.
TEST(PinnedIconTest, AnUnpinnedRecordsIconIsNotServedAnyMore) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  ASSERT_NE(f.actions.IconOf("A"), nullptr);
  f.actions.Unpin(At(), {}, "A");
  EXPECT_EQ(f.actions.IconOf("A"), nullptr);
  EXPECT_EQ(f.actions.IconRevision("A"), 0u);
}

TEST(PinnedIconTest, ARecordDeletedElsewhereLeavesNothingBehind) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.store.favicons["A"] = SolidFavicon(16, 16, 10);
  f.actions.View(At(), {});
  f.store.records.clear();  // Deleted by another Phi window or device.
  f.actions.View(At(), {});
  EXPECT_EQ(f.actions.IconOf("A"), nullptr);
}

TEST(PinnedIconTest, ARecordWithoutAnIconIsReadFromTheStoreOnce) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  for (int i = 0; i < 6; ++i) {
    f.actions.View(At(), {});
  }
  EXPECT_EQ(f.store.favicon_reads, 1);
}

// Finding 11: an ask pending when the record goes does not bring it back.
TEST(PinnedIconTest, AnAskPendingWhenTheRecordIsDeletedLeavesNothingKept) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.View(At(), {});  // The ask is out: a miss is kept for the record.
  ASSERT_EQ(f.actions.KeptIcons(), 1u);
  f.store.records.clear();
  f.backend.url_favicons["https://a/"] = SolidFavicon(16, 16, 50);
  f.actions.OnFaviconReady();  // The icon lands after the record is gone.
  EXPECT_TRUE(f.actions.View(At(), {}).cells.empty());
  EXPECT_EQ(f.actions.KeptIcons(), 0u);
  EXPECT_EQ(f.actions.IconOf("A"), nullptr);
  EXPECT_EQ(f.backend.CountCalls("favurl"), 1);  // Nobody asked again.
}

TEST(PinnedIconTest, ABrowserThatClosedTakesWhatWasKeptForItAway) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  TabItem open = Tab(5, "https://a/", "A");
  open.favicon = 4;
  f.backend.favicons[5] = SolidFavicon(16, 16, 70);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  ASSERT_EQ(Writes(f.store, "A"), 1);
  f.actions.ForgetInstance(7);
  // A new Browser gets the same id 7 and its tab the same id 5 and the same
  // revision 4 (the counters start again), but this tab's favicon is another
  // one: it must be looked at afresh, not taken for the old tab.
  f.backend.favicons[5] = SolidFavicon(16, 16, 71);
  f.actions.SaveFavicons(At(), f.actions.View(At(), {open}));
  EXPECT_EQ(Writes(f.store, "A"), 2);
  EXPECT_EQ(f.store.favicons["A"].bgra, SolidFavicon(16, 16, 71).bgra);
}

// Finding 8: a failed move is told.
TEST(PinnedActionsTest, AMoveThatFailsIsReportedAndTheTagStillCleared) {
  Fixture f;
  f.store.records = {Rec("A", "https://a/")};
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&problems](const std::string& text) { problems.push_back(text); });
  f.backend.moves_to_end_succeed = false;
  f.actions.Unpin(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_EQ(problems.size(), 1u);
  EXPECT_EQ(f.backend.CountCalls("tag 7 5 "), 1);
  EXPECT_EQ(f.backend.CountCalls("unkeep 7 5"), 1);
}

// --- "Keep pinned tabs loaded" -----------------------------------------------
// Mac pushes isPinned && the setting on every pinned assignment, on a new
// page and on a change of the setting (Tab.swift:95-97, :376-388, :599-602).

std::vector<std::string> KeepCalls(const FakeTabBackend& backend) {
  std::vector<std::string> kept;
  for (const std::string& call : backend.calls) {
    if (call.rfind("keep ", 0) == 0 || call.rfind("unkeep ", 0) == 0) {
      kept.push_back(call);
    }
  }
  return kept;
}

// One pass over a Browser's pinned area, as AfterSend does it.
void Refresh(Fixture& f, int64_t instance) {
  const PinnedActions::Where where = AtInstance(instance);
  const PinnedView view =
      f.actions.View(where, f.backend.windows[instance].items);
  f.actions.ClearOrphans(where, view);
  f.actions.KeepLoaded(where, view);
}

// Record A open as tab 5 in Browser 7 and as tab 6 in Browser 8.
void OpenInTwoBrowsers(Fixture& f) {
  f.store.records = {Rec("A", "https://a/")};
  f.backend.windows[7].items = {Tab(5, "https://a/", "A")};
  f.backend.windows[8].items = {Tab(6, "https://a/", "A")};
}

TEST(PinnedKeepLoadedSettingTest, OffNoPathMarksATab) {
  Fixture f;
  f.actions.SetKeepPinnedTabsLoaded(false);
  f.store.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  f.actions.Click(At(), {}, "A");
  f.actions.Pin(At(), {Tab(1, "https://x/")}, 1);
  f.backend.windows[7].items = {Tab(5, "https://b/", "B")};
  Refresh(f, 7);
  EXPECT_EQ(KeepCalls(f.backend), std::vector<std::string>());
}

TEST(PinnedKeepLoadedSettingTest, TurningOffUnmarksEveryBrowsersTabsOnce) {
  Fixture f;
  OpenInTwoBrowsers(f);
  Refresh(f, 7);
  Refresh(f, 8);
  f.backend.calls.clear();
  f.actions.SetKeepPinnedTabsLoaded(false);
  f.actions.SetKeepPinnedTabsLoaded(false);
  Refresh(f, 7);
  Refresh(f, 8);
  EXPECT_EQ(KeepCalls(f.backend),
            (std::vector<std::string>{"unkeep 7 5", "unkeep 8 6"}));
}

TEST(PinnedKeepLoadedSettingTest, TurningOnMarksEveryOpenedPinnedTabOnce) {
  Fixture f;
  f.actions.SetKeepPinnedTabsLoaded(false);
  OpenInTwoBrowsers(f);
  f.backend.windows[8].items.push_back(Tab(9, "https://y/"));
  Refresh(f, 7);
  Refresh(f, 8);
  f.actions.SetKeepPinnedTabsLoaded(true);
  EXPECT_EQ(KeepCalls(f.backend),
            (std::vector<std::string>{"keep 7 5", "keep 8 6"}));
  Refresh(f, 7);
  Refresh(f, 8);
  f.actions.SetKeepPinnedTabsLoaded(true);
  EXPECT_EQ(KeepCalls(f.backend),
            (std::vector<std::string>{"keep 7 5", "keep 8 6"}));
}

TEST(PinnedKeepLoadedSettingTest, TurningOnLeavesOutWhatIsNoPinnedTabAnyMore) {
  Fixture f;
  f.actions.SetKeepPinnedTabsLoaded(false);
  OpenInTwoBrowsers(f);
  Refresh(f, 7);
  Refresh(f, 8);
  // Browser 7 closed; the record deleted before the setting comes back on.
  f.actions.ForgetInstance(7);
  f.store.records.clear();
  f.actions.SetKeepPinnedTabsLoaded(true);
  EXPECT_EQ(KeepCalls(f.backend), std::vector<std::string>());
}

TEST(PinnedKeepLoadedSettingTest, AMarkGivenBackIsUnmarkedByUnpin) {
  Fixture f;
  f.actions.SetKeepPinnedTabsLoaded(false);
  OpenInTwoBrowsers(f);
  Refresh(f, 7);
  f.actions.SetKeepPinnedTabsLoaded(true);
  f.backend.calls.clear();
  f.actions.Unpin(At(), f.backend.windows[7].items, "A");
  EXPECT_EQ(KeepCalls(f.backend), (std::vector<std::string>{"unkeep 7 5"}));
}

TEST(PinnedKeepLoadedSettingTest, OffUnpinSendsNoCall) {
  Fixture f;
  OpenInTwoBrowsers(f);
  Refresh(f, 7);
  f.actions.SetKeepPinnedTabsLoaded(false);
  f.backend.calls.clear();
  f.actions.Unpin(At(), f.backend.windows[7].items, "A");
  EXPECT_EQ(KeepCalls(f.backend), std::vector<std::string>());
}

// Mac detaches the tab of a removed record whatever the setting says
// (BrowserState.swift:8604-8617). No call is sent for a tab that carries no
// mark (Mac would push false again, to the same effect).
TEST(PinnedKeepLoadedSettingTest, OffAnOrphanStillGoesToTheEndWithNoCall) {
  for (const bool off_from_the_start : {false, true}) {
    SCOPED_TRACE(off_from_the_start);
    Fixture f;
    f.actions.SetKeepPinnedTabsLoaded(!off_from_the_start);
    OpenInTwoBrowsers(f);
    Refresh(f, 8);
    f.actions.SetKeepPinnedTabsLoaded(false);
    f.store.records.clear();
    f.backend.calls.clear();
    Refresh(f, 8);
    EXPECT_EQ(f.backend.calls,
              (std::vector<std::string>{"tag 8 6 ", "toend 8 6"}));
  }
}

// The same for a tab bound by a press while the setting was off, before any
// refresh saw it.
TEST(PinnedKeepLoadedSettingTest, OffATabJustBoundIsStillAnOrphanOfOurs) {
  Fixture f;
  f.actions.SetKeepPinnedTabsLoaded(false);
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Click(At(), {}, "A");
  f.store.records.clear();
  f.backend.windows[7].items = {Tab(9000, "https://a/", "A")};
  f.backend.calls.clear();
  Refresh(f, 7);
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 9000 ", "toend 7 9000"}));
}

}  // namespace

// An unpinned tab or split goes where new tabs open (Mac
// newTabPositionIndex, BrowserState.swift:5536-5547): before the first tab
// of the normal list when "new tabs at top" is on, the end when it is off.
// The test's anchor is tab 3, the first normal tab.
namespace {

void AtTheTop(Fixture& f) {
  f.actions.SetNewTabAnchor([](int64_t) { return 3; });
}

}  // namespace

// Mac toggleTabPinStatus, BrowserState.swift:6724 (placeAtNewTabPosition).
TEST(PinnedActionsTest, AtTheTopUnpinOfAnOpenCellPutsTheTabFirst) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(5, "https://a/", "A"), Tab(3, "https://c/")}, "A");
  EXPECT_EQ(f.backend.calls, (std::vector<std::string>{
                                 "tag 7 5 ", "before 7 5 3", "unkeep 7 5"}));
}

TEST(PinnedActionsTest, WithNoNormalTabTheAnchorIsZeroAndUnpinGoesToTheEnd) {
  Fixture f;
  f.actions.SetNewTabAnchor([](int64_t) { return 0; });
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(5, "https://a/", "A")}, "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "toend 7 5", "unkeep 7 5"}));
}

// Mac toggleTabPinStatus' closed branch, BrowserState.swift:6725-6741
// (createTabAtNewTabPosition, no focus, :5567).
TEST(PinnedActionsTest, AtTheTopUnpinOfAClosedCellPlacesTheNewTabFirst) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(1, "https://x/", "", true), Tab(3, "https://c/")},
                  "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"background 7 https://a/ 3",
                                      "place 7 9000 3"}));
}

TEST(PinnedActionsTest, AtTheTopUnpinOfAClosedCellThatFallsBackPlacesItToo) {
  Fixture f;
  AtTheTop(f);
  f.backend.background_succeeds = false;
  f.store.records = {Rec("A", "https://a/")};
  f.actions.Unpin(At(), {Tab(1, "https://x/", "", true), Tab(3, "https://c/")},
                  "A");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"background 7 https://a/ 3",
                                      "open 7 https://a/", "place 7 9000 3",
                                      "activate 7 1"}));
}

// Mac unpinSplitPanesIntoNormalList, BrowserState.swift:8817-: the split
// stays one block (one move takes it whole), panes in slot order.
TEST(PinnedActionsTest, AtTheTopUnpinSplitOfALiveSplitPutsItFirstWhole) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(At(),
                       {Pane(5, "https://l/", "s1", "L"),
                        Pane(6, "https://r/", "s1", "R"), Tab(3, "https://c/")},
                       "R");
  EXPECT_EQ(f.backend.calls,
            (std::vector<std::string>{"tag 7 5 ", "unkeep 7 5", "tag 7 6 ",
                                      "unkeep 7 6", "before 7 5 3"}));
}

TEST(PinnedActionsTest, AtTheTopUnpinSplitOfAnUnsplitPairKeepsTheOrder) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(At(),
                       {Tab(5, "https://l/", "L"), Tab(6, "https://r/", "R"),
                        Tab(3, "https://c/")},
                       "L");
  EXPECT_EQ(
      f.backend.calls,
      (std::vector<std::string>{"tag 7 5 ", "unkeep 7 5", "tag 7 6 ",
                                "unkeep 7 6", "before 7 5 3", "before 7 6 3"}));
}

// Mac unpinClosedPinnedSplit(insertionIndex: newTabPositionIndex),
// BrowserState.swift:6731-6741, BrowserState+Split.swift:387-399.
TEST(PinnedActionsTest, AtTheTopUnpinSplitOfAClosedPairPutsTheNewSplitFirst) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.backend.windows[7].items = {Tab(3, "https://c/")};
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("split ", 0) == 0) {
      // The framework's strip once the split stands at the end.
      TabItem left = Tab(9000, "https://l/");
      left.split_id = "s1";
      TabItem right = Tab(9001, "https://r/");
      right.split_id = "s1";
      f.backend.windows[7].items.push_back(left);
      f.backend.windows[7].items.push_back(right);
    }
  };
  f.actions.UnpinSplit(At(), {Tab(3, "https://c/")}, "L");
  EXPECT_EQ(f.backend.CountCalls("before 7 9000 3"), 1);
  EXPECT_EQ(f.backend.CountCalls("before 7 9001"), 0);
}

TEST(PinnedActionsTest, AtTheTopUnpinSplitOfAHalfOpenPairPutsTheNewSplitFirst) {
  Fixture f;
  AtTheTop(f);
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.backend.windows[7].items = {Tab(3, "https://c/"),
                                Tab(5, "https://l/", "L")};
  f.backend.on_call = [&](const std::string& call) {
    if (call.rfind("split ", 0) == 0) {
      TabItem left = Tab(9000, "https://l/");
      left.split_id = "s1";
      TabItem right = Tab(9001, "https://r/");
      right.split_id = "s1";
      f.backend.windows[7].items.push_back(left);
      f.backend.windows[7].items.push_back(right);
    }
  };
  f.actions.UnpinSplit(At(), {Tab(3, "https://c/"), Tab(5, "https://l/", "L")},
                       "L");
  EXPECT_EQ(f.backend.CountCalls("before 7 9000 3"), 1);
  EXPECT_EQ(f.backend.CountCalls("close 7 5"), 1);
}

// The setting off: the anchor is 0 and nothing differs from the end of the
// list (the
// older tests above pin each path's calls).
TEST(PinnedActionsTest, WithTheSettingOffNothingIsMovedBefore) {
  Fixture f;
  f.actions.SetNewTabAnchor([](int64_t) { return 0; });
  f.store.records = {Paired("L", "https://l/", "R"),
                     Paired("R", "https://r/", "L")};
  f.actions.UnpinSplit(
      At(),
      {Pane(5, "https://l/", "s1", "L"), Pane(6, "https://r/", "s1", "R")},
      "L");
  EXPECT_EQ(f.backend.CountCalls("before"), 0);
  EXPECT_EQ(f.backend.CountCalls("toend 7 5"), 1);
}

// --- A pane added to a live pinned split (Mac makeSplitNormalOpened,
// BrowserState+Split.swift:1692-1717, and
// demotePinnedSplitLeavingPlaceholder, :1723-1760) ---

namespace {

// The records of a unit `guids` with titles "T<guid>", after a pinned tab X.
std::vector<PinRecord> UnitAfterX(const std::vector<std::string>& guids,
                                  const char* layout = "vertical") {
  std::vector<PinRecord> records = {Rec("X", "https://x/")};
  for (PinRecord record : Unit(guids, layout)) {
    record.title = "T" + record.guid;
    records.push_back(record);
  }
  return records;
}

// The live panes 5, 6, ... of split "s1", bound to `guids` and showing pages
// other than the saved ones; then the normal tab 3.
std::vector<TabItem> LivePanes(const std::vector<std::string>& guids) {
  std::vector<TabItem> tabs;
  for (size_t i = 0; i < guids.size(); ++i) {
    tabs.push_back(Pane(static_cast<int>(5 + i),
                        ("https://now-" + guids[i] + "/").c_str(), "s1",
                        guids[i].c_str(), i == 0));
  }
  tabs.push_back(Tab(3, "https://n/"));
  return tabs;
}

int StoreCalls(const FakePinStore& store, const std::string& prefix) {
  return static_cast<int>(std::count_if(store.calls.begin(), store.calls.end(),
                                        [&prefix](const std::string& call) {
                                          return call.rfind(prefix, 0) == 0;
                                        }));
}

}  // namespace

// Two and three panes: ONE create of a unit with the same panes in order,
// their saved addresses and titles and the split's layout, before the old
// unit's first row (:1739-1759), then ONE whole-unit delete of the old one,
// so the new unit ends at the row the old one had; the panes lose their
// marks and the split goes before the first normal tab whole (:1744,
// insertIndex 0); the pane may be added. Mac deletes first; creating first
// keeps the saved addresses when the create is refused.
TEST(PinnedActionsTest, FreeingALivePinnedSplitLeavesAClosedUnitInItsPlace) {
  for (const std::vector<std::string>& guids :
       {std::vector<std::string>{"a", "b"},
        std::vector<std::string>{"a", "b", "c"}}) {
    SCOPED_TRACE(guids.size());
    Fixture f;
    f.store.records = UnitAfterX(guids, "horizontal");
    f.store.records.push_back(Rec("Z", "https://z/"));
    std::vector<int32_t> ids;
    for (size_t i = 0; i < guids.size(); ++i) {
      ids.push_back(static_cast<int32_t>(5 + i));
    }
    EXPECT_TRUE(f.actions.FreeSplitForNewPane(
        At(), LivePanes(guids), Split("s1", ids, /*stacked=*/true), 3));
    std::string create = "unit P S horizontal";
    for (const std::string& guid : guids) {
      create += " https://" + guid + "/";
    }
    create += " at 1";
    EXPECT_EQ(f.store.calls,
              (std::vector<std::string>{create, "remove unit a"}));
    ASSERT_EQ(f.store.records.size(), guids.size() + 2);
    EXPECT_EQ(f.store.records.front().guid, "X");
    EXPECT_EQ(f.store.records.back().guid, "Z");
    for (size_t i = 0; i < guids.size(); ++i) {
      const PinRecord& made = f.store.records[1 + i];
      EXPECT_EQ(made.url, "https://" + guids[i] + "/");
      EXPECT_EQ(made.title, "T" + guids[i]);
      EXPECT_EQ(made.unit.size(), guids.size());
      EXPECT_EQ(made.layout, "horizontal");
    }
    std::vector<std::string> expected;
    for (int32_t id : ids) {
      expected.push_back("tag 7 " + std::to_string(id) + " ");
      expected.push_back("unkeep 7 " + std::to_string(id));
    }
    expected.push_back("before 7 5 3");
    EXPECT_EQ(f.backend.calls, expected);
  }
}

// No normal tab: the split goes to the end of the strip.
TEST(PinnedActionsTest, FreeingALivePinnedSplitWithNoNormalTabPutsItLast) {
  Fixture f;
  f.store.records = UnitAfterX({"a", "b"});
  std::vector<TabItem> tabs = LivePanes({"a", "b"});
  tabs.pop_back();
  EXPECT_TRUE(
      f.actions.FreeSplitForNewPane(At(), tabs, Split("s1", {5, 6}), 0));
  EXPECT_EQ(f.backend.CountCalls("toend 7 5"), 1);
  EXPECT_EQ(StoreCalls(f.store, "unit"), 1);
}

// A pane of the unit closed (the live split of two out of a unit of three):
// freed as well, and the closed unit left has every pane of the unit, the
// closed one's saved address included (Mac :1736-1752; the whole-unit delete
// takes the closed record too, so no second delete).
TEST(PinnedActionsTest, FreeingAPinnedSplitWithAPaneClosedKeepsEveryPane) {
  Fixture f;
  f.store.records = UnitAfterX({"a", "b", "c"});
  EXPECT_TRUE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                            Split("s1", {5, 6}), 3));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "unit P S vertical https://a/ https://b/ https://c/ at 1",
                "remove unit a"}));
}

// A record without an address takes the live page's (Mac :1730); a closed
// record without one: nothing is written and the pane is not added
// (:1737-1738).
TEST(PinnedActionsTest, FreeingAPinnedSplitNeedsAnAddressForEveryPane) {
  {
    Fixture f;
    f.store.records = UnitAfterX({"a", "b"});
    f.store.records[2].url = "";
    EXPECT_TRUE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                              Split("s1", {5, 6}), 3));
    ASSERT_FALSE(f.store.calls.empty());
    EXPECT_EQ(f.store.calls.front(),
              "unit P S vertical https://a/ https://now-b/ at 1");
  }
  {
    Fixture f;
    f.store.records = UnitAfterX({"a", "b", "c"});
    f.store.records[3].url = "";
    EXPECT_FALSE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                               Split("s1", {5, 6}), 3));
    EXPECT_TRUE(f.store.calls.empty());
    EXPECT_TRUE(f.backend.calls.empty());
  }
}

// The create refused: nothing was written, the split stays pinned and the
// pane is not added; the problem is told.
TEST(PinnedActionsTest, FreeingAPinnedSplitWhoseCreateIsRefusedChangesNothing) {
  Fixture f;
  f.store.records = UnitAfterX({"a", "b"});
  f.store.unit_succeeds = false;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&problems](const std::string& text) { problems.push_back(text); });
  const std::vector<PinRecord> before = f.store.records;
  EXPECT_FALSE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                             Split("s1", {5, 6}), 3));
  EXPECT_EQ(f.store.calls,
            (std::vector<std::string>{
                "unit P S vertical https://a/ https://b/ at 1"}));
  EXPECT_EQ(f.store.records.size(), before.size());
  EXPECT_EQ(problems.size(), 1u);
  EXPECT_TRUE(f.backend.calls.empty());
}

// The create accepted, the old unit's delete refused: the unit just created
// is removed again, the problem is told once, the split stays pinned and the
// pane is not added (Mac :1711-1712). If that removal is refused too, a
// second problem line and nothing else.
TEST(PinnedActionsTest,
     FreeingAPinnedSplitWhoseDeleteIsRefusedTakesTheCopyBack) {
  {
    Fixture f;
    f.store.records = UnitAfterX({"a", "b"});
    f.store.remove_refused = {"a"};
    std::vector<std::string> problems;
    f.actions.SetProblemSink(
        [&problems](const std::string& text) { problems.push_back(text); });
    EXPECT_FALSE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                               Split("s1", {5, 6}), 3));
    EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                                 "unit P S vertical https://a/ https://b/ at 1",
                                 "remove unit a", "remove unit G1"}));
    ASSERT_EQ(f.store.records.size(), 3u);
    EXPECT_EQ(f.store.records[1].guid, "a");
    EXPECT_EQ(f.store.records[2].guid, "b");
    EXPECT_EQ(problems.size(), 1u);
    EXPECT_TRUE(f.backend.calls.empty());
  }
  {
    Fixture f;
    f.store.records = UnitAfterX({"a", "b"});
    f.store.remove_refused = {"a", "G1"};
    std::vector<std::string> problems;
    f.actions.SetProblemSink(
        [&problems](const std::string& text) { problems.push_back(text); });
    EXPECT_FALSE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                               Split("s1", {5, 6}), 3));
    EXPECT_EQ(f.store.calls.size(), 3u);
    EXPECT_EQ(problems.size(), 2u);
    EXPECT_TRUE(f.backend.calls.empty());
  }
}

// The place counts rows, not cells: a pinned pair and a single pin before
// the unit make its index 3, and the new unit sits there, before the pin
// after it.
TEST(PinnedActionsTest, FreeingAPinnedSplitCountsTheRowsBeforeIt) {
  Fixture f;
  f.store.records = Unit({"p", "q"});
  f.store.records.push_back(Rec("S", "https://s/"));
  const std::vector<PinRecord> unit = Unit({"a", "b"});
  f.store.records.insert(f.store.records.end(), unit.begin(), unit.end());
  f.store.records.push_back(Rec("Z", "https://z/"));
  EXPECT_TRUE(f.actions.FreeSplitForNewPane(At(), LivePanes({"a", "b"}),
                                            Split("s1", {5, 6}), 3));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                               "unit P S vertical https://a/ https://b/ at 3",
                               "remove unit a"}));
  std::vector<std::string> order;
  order.reserve(f.store.records.size());
  for (const PinRecord& record : f.store.records) {
    order.push_back(record.guid);
  }
  EXPECT_EQ(order, (std::vector<std::string>{"p", "q", "S", "G1", "G2", "Z"}));
}

// A pane whose mark is from before a change of scope: it is resolved as the
// pinned view resolves it (PinStore::ResolvePin), so a split the view shows
// as pinned is freed, never passed through as a normal split.
TEST(PinnedActionsTest, FreeingAPinnedSplitResolvesAnOldMark) {
  Fixture f;
  f.store.records = UnitAfterX({"a", "b"});
  f.store.resolves = {{"old-a", "a"}, {"old-b", "b"}};
  std::vector<TabItem> tabs = LivePanes({"a", "b"});
  tabs[0].tag = "old-a";
  tabs[1].tag = "old-b";
  EXPECT_TRUE(
      f.actions.FreeSplitForNewPane(At(), tabs, Split("s1", {5, 6}), 3));
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{
                               "unit P S vertical https://a/ https://b/ at 1",
                               "remove unit a"}));
  EXPECT_EQ(f.backend.CountCalls("before 7 5 3"), 1);
}

// A normal split, or one with a tab bound to no pinned record, is no pinned
// split (Mac isSplitMembersAllPinned, :410-418): nothing to do, the pane may
// be added. Pinned tabs of no common unit in one split: still pinned after,
// so the pane is not added (:1729-1735, :1711-1712).
TEST(PinnedActionsTest, FreeingASplitThatIsNotAPinnedUnit) {
  {
    Fixture f;
    f.store.records = UnitAfterX({"a", "b"});
    const std::vector<TabItem> tabs = {Pane(5, "https://p/", "s1"),
                                       Pane(6, "https://a/", "s1", "a")};
    EXPECT_TRUE(
        f.actions.FreeSplitForNewPane(At(), tabs, Split("s1", {5, 6}), 0));
    EXPECT_TRUE(f.store.calls.empty());
    EXPECT_TRUE(f.backend.calls.empty());
  }
  {
    Fixture f;
    f.store.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
    const std::vector<TabItem> tabs = {Pane(5, "https://a/", "s1", "A"),
                                       Pane(6, "https://b/", "s1", "B")};
    EXPECT_FALSE(
        f.actions.FreeSplitForNewPane(At(), tabs, Split("s1", {5, 6}), 0));
    EXPECT_TRUE(f.store.calls.empty());
    EXPECT_TRUE(f.backend.calls.empty());
  }
  {
    // A pane of the split not listed yet (Mac :1726): not taken apart.
    Fixture f;
    f.store.records = UnitAfterX({"a", "b"});
    std::vector<TabItem> tabs = LivePanes({"a", "b"});
    tabs.erase(tabs.begin() + 1);
    EXPECT_FALSE(
        f.actions.FreeSplitForNewPane(At(), tabs, Split("s1", {5, 6}), 3));
    EXPECT_TRUE(f.store.calls.empty());
    EXPECT_TRUE(f.backend.calls.empty());
  }
}

// --- The layout of a pinned split ---

namespace {

// The Browser as the framework holds it: a layout call lays the split out
// before it returns (the framework's UpdateSplitView changes the strip
// model at once), so the next snapshot shows it.
struct LayoutFixture : Fixture {
  LayoutFixture(std::vector<TabItem> tabs, std::vector<TabSplit> splits) {
    backend.windows[7].items = std::move(tabs);
    backend.windows[7].splits = std::move(splits);
    backend.on_call = [this](const std::string& call) {
      std::istringstream in(call);
      std::string verb;
      int64_t window = 0;
      std::string split;
      std::string layout;
      in >> verb >> window >> split >> layout;
      if (verb != "layout" || !backend.actions_succeed) {
        return;
      }
      for (TabSplit& live : backend.windows[window].splits) {
        if (live.id == split) {
          live.horizontal = layout == "horizontal";
        }
      }
    };
  }
  // The refresh pass of the Browser (after each send of the tab lists).
  void Pass() { actions.FollowSplitLayouts(At()); }
  // The framework lays the split out by itself (the agent channel, say).
  void LayOut(const char* split, bool horizontal) {
    for (TabSplit& live : backend.windows[7].splits) {
      if (live.id == split) {
        live.horizontal = horizontal;
      }
    }
  }
  int LayoutCalls() const { return backend.CountCalls("layout"); }
  int StoreWrites() const {
    return static_cast<int>(std::count_if(
        store.calls.begin(), store.calls.end(),
        [](const std::string& call) { return call.rfind("layout", 0) == 0; }));
  }
};

std::vector<TabItem> PanesOf(const std::vector<std::string>& guids) {
  std::vector<TabItem> tabs;
  for (size_t i = 0; i < guids.size(); ++i) {
    tabs.push_back(Pane(static_cast<int>(5 + i),
                        ("https://" + guids[i] + "/").c_str(), "s1",
                        guids[i].c_str()));
  }
  return tabs;
}

std::vector<int32_t> IdsOf(const std::vector<TabItem>& tabs) {
  std::vector<int32_t> ids;
  ids.reserve(tabs.size());
  for (const TabItem& tab : tabs) {
    ids.push_back(tab.id);
  }
  return ids;
}

}  // namespace

// Convert on a live pinned split (Mac updateSplitLayout,
// BrowserState+Split.swift:866-871, persistRepresentedSplitLayout
// :1014-1020): the unit is written first, in one call, then the live split
// takes the layout; the passes after it make no call and no write.
TEST(PinnedActionsTest, ConvertOnALivePinnedSplitWritesTheUnitThenLaysItOut) {
  for (const std::vector<std::string>& guids :
       {std::vector<std::string>{"a", "b"},
        std::vector<std::string>{"a", "b", "c"},
        std::vector<std::string>{"a", "b", "c", "d"}}) {
    const std::vector<TabItem> tabs = PanesOf(guids);
    LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
    f.store.records = Unit(guids);
    f.Pass();
    // The store has been written when the split is laid out.
    size_t written_before_layout = 0;
    f.backend.on_call = [&, inner = f.backend.on_call](const std::string& c) {
      if (c.rfind("layout", 0) == 0) {
        written_before_layout = f.store.calls.size();
      }
      inner(c);
    };
    EXPECT_TRUE(f.actions.ConvertPinnedSplit(At(), "b", /*horizontal=*/true));
    EXPECT_EQ(written_before_layout, 1u);
    EXPECT_EQ(f.store.calls, (std::vector<std::string>{"layout b horizontal"}));
    EXPECT_EQ(f.backend.CountCalls("layout 7 s1 horizontal"), 1);
    for (const PinRecord& record : f.store.records) {
      EXPECT_EQ(record.layout, "horizontal");
    }
    f.Pass();
    f.Pass();
    EXPECT_EQ(f.LayoutCalls(), 1);
    EXPECT_EQ(f.StoreWrites(), 1);
  }
}

// The store refuses: no layout call, the records as they were, the problem
// told once; the passes after it change nothing either. Choice: Mac's store
// refuses with no message (PinStore.swift:364-377) and its split is laid
// out first (BrowserState+Split.swift:866-871); here the store goes first
// and a refusal is reported, as the other pinned writes are.
TEST(PinnedActionsTest, ARefusedConvertChangesNothing) {
  const std::vector<TabItem> tabs = PanesOf({"a", "b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  f.store.layout_succeeds = false;
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& problem) { problems.push_back(problem); });
  f.Pass();
  EXPECT_FALSE(f.actions.ConvertPinnedSplit(At(), "a", /*horizontal=*/true));
  EXPECT_EQ(f.LayoutCalls(), 0);
  EXPECT_EQ(f.store.records[0].layout, "vertical");
  EXPECT_EQ(problems.size(), 1u);
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 0);
}

// Convert on a closed cell (Mac convertClosedPinnedSplitLayout,
// Tab+Sidebar.swift:1257-1262): only the records change; the next press
// opens the split in the new layout.
TEST(PinnedActionsTest, ConvertOnAClosedPinnedSplitChangesOnlyTheRecords) {
  LayoutFixture f({Tab(1, "https://x/", "", true)}, {});
  f.store.records = Unit({"a", "b", "c"});
  EXPECT_TRUE(f.actions.ConvertPinnedSplit(At(), "a", /*horizontal=*/true));
  EXPECT_EQ(f.LayoutCalls(), 0);
  EXPECT_EQ(f.store.records[2].layout, "horizontal");
  f.actions.Click(At(), {Tab(1, "https://x/", "", true)}, "a");
  EXPECT_EQ(f.backend.CountCalls("split 7 9000 9001"), 1);
  EXPECT_EQ(f.backend.CountCalls("layout 7 s1 horizontal"), 1);
}

// A record in no unit is no pinned split: nothing is written (Mac offers
// Convert only with a split membership, Tab+Sidebar.swift:198, :283).
TEST(PinnedActionsTest, ConvertOnASinglePinWritesNothing) {
  LayoutFixture f({}, {});
  f.store.records = {Rec("A", "https://a/")};
  EXPECT_FALSE(f.actions.ConvertPinnedSplit(At(), "A", true));
  EXPECT_TRUE(f.store.calls.empty());
}

// Partly open: the live split of the open panes takes the new layout too
// (Mac adopts what its records hold into a live pinned split,
// BrowserState+Split.swift:1432-1443, once its write has landed).
TEST(PinnedActionsTest, ConvertOnAPartlyOpenUnitLaysOutItsLiveSplit) {
  const std::vector<TabItem> tabs = PanesOf({"b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  EXPECT_TRUE(f.actions.ConvertPinnedSplit(At(), "a", /*horizontal=*/true));
  EXPECT_EQ(f.backend.CountCalls("layout 7 s1 horizontal"), 1);
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 1);
  EXPECT_EQ(f.StoreWrites(), 1);
}

// The framework lays a live pinned split out anew (Mac
// handleSplitVisualsChanged, BrowserState+Split.swift:653-663: written only
// when the layout changed): the unit is written once with it, and the
// passes after it neither write nor lay out.
TEST(PinnedActionsTest, ALayoutTheFrameworkReportsIsStoredOnce) {
  const std::vector<TabItem> tabs = PanesOf({"a", "b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  f.Pass();
  EXPECT_EQ(f.StoreWrites(), 0);
  f.LayOut("s1", true);
  f.Pass();
  EXPECT_EQ(f.store.calls, (std::vector<std::string>{"layout a horizontal"}));
  EXPECT_EQ(f.store.records[1].layout, "horizontal");
  f.Pass();
  f.Pass();
  EXPECT_EQ(f.StoreWrites(), 1);
  EXPECT_EQ(f.LayoutCalls(), 0);
}

// The records come to hold another layout (another device converted the
// unit; Mac reconcilePinnedSplitPartners, BrowserState+Split.swift:
// 1432-1443, adoptStoredPinnedSplitLayout :873-882): the live split is laid
// out that way and nothing is written; the passes after it do nothing.
TEST(PinnedActionsTest, ALayoutThatLandsIsAdoptedWithoutAWrite) {
  for (const std::vector<std::string>& guids :
       {std::vector<std::string>{"a", "b"},
        std::vector<std::string>{"a", "b", "c", "d"}}) {
    const std::vector<TabItem> tabs = PanesOf(guids);
    LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
    f.store.records = Unit(guids);
    f.Pass();
    f.store.records = Unit(guids, "horizontal");
    f.Pass();
    EXPECT_EQ(f.backend.CountCalls("layout 7 s1 horizontal"), 1);
    EXPECT_TRUE(f.store.calls.empty());
    f.Pass();
    f.Pass();
    EXPECT_EQ(f.LayoutCalls(), 1);
    EXPECT_TRUE(f.store.calls.empty());
    // And back: a second change that lands is adopted as well.
    f.store.records = Unit(guids);
    f.Pass();
    EXPECT_EQ(f.backend.CountCalls("layout 7 s1 vertical"), 1);
    EXPECT_TRUE(f.store.calls.empty());
  }
}

// A split first seen with another layout than its records (panes that
// joined a split one of them was still in get none; Mac adopts at its next
// delivery, :1432-1443): the records' layout, no write.
TEST(PinnedActionsTest, ASplitFirstSeenTakesItsRecordsLayout) {
  const std::vector<TabItem> tabs = PanesOf({"a", "b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"}, "horizontal");
  f.Pass();
  EXPECT_EQ(f.backend.CountCalls("layout 7 s1 horizontal"), 1);
  EXPECT_TRUE(f.store.calls.empty());
}

// Records that disagree (a landing in progress wrote some members only;
// Mac :1428-1443 adopts only one layout every record holds): nothing, until
// they agree.
TEST(PinnedActionsTest, RecordsThatDisagreeOnTheLayoutAreNotAdopted) {
  const std::vector<TabItem> tabs = PanesOf({"a", "b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  f.Pass();
  f.store.records[1].layout = "horizontal";
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 0);
  EXPECT_TRUE(f.store.calls.empty());
  f.store.records = Unit({"a", "b", "c"}, "horizontal");
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 1);
}

// A split with a pane bound to no record is an ordinary split (Mac skips a
// group with a pane without a record, :1407-1411): its records' layout is
// not adopted and its own layout is not written.
TEST(PinnedActionsTest, ASplitWithAnUnboundPaneIsLeftAlone) {
  std::vector<TabItem> tabs = PanesOf({"a", "b"});
  tabs.push_back(Pane(9, "https://n/", "s1"));
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  f.Pass();
  f.store.records = Unit({"a", "b", "c"}, "horizontal");
  f.Pass();
  f.LayOut("s1", true);
  f.Pass();
  f.LayOut("s1", false);
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 0);
  EXPECT_TRUE(f.store.calls.empty());
}

// Panes of two different units in one split: not one pinned split (Mac
// requires the open panes within one unit's stored links,
// BrowserState+Split.swift:1440).
TEST(PinnedActionsTest, ASplitOfPanesOfTwoUnitsIsLeftAlone) {
  LayoutFixture f(
      {Pane(5, "https://a/", "s1", "a"), Pane(6, "https://c/", "s1", "c")},
      {Split("s1", {5, 6})});
  f.store.records = Unit({"a", "b"});
  for (PinRecord& record : Unit({"c", "d"}, "horizontal")) {
    f.store.records.push_back(record);
  }
  f.Pass();
  f.LayOut("s1", true);
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 0);
  EXPECT_TRUE(f.store.calls.empty());
}

// The framework's new layout is refused by the store: told once, and the
// next pass lays the split out as the records still hold it, as Mac's
// reconcile does once its write is no longer in flight
// (BrowserState+Split.swift:1466-1472, :1432-1443); after that nothing.
TEST(PinnedActionsTest,
     ARefusedWriteOfTheFrameworksLayoutGoesBackToTheRecords) {
  const std::vector<TabItem> tabs = PanesOf({"a", "b", "c"});
  LayoutFixture f(tabs, {Split("s1", IdsOf(tabs))});
  f.store.records = Unit({"a", "b", "c"});
  std::vector<std::string> problems;
  f.actions.SetProblemSink(
      [&](const std::string& problem) { problems.push_back(problem); });
  f.Pass();
  f.store.layout_succeeds = false;
  f.LayOut("s1", true);
  f.Pass();
  EXPECT_EQ(problems.size(), 1u);
  EXPECT_EQ(f.store.records[0].layout, "vertical");
  f.Pass();
  EXPECT_EQ(f.backend.CountCalls("layout 7 s1 vertical"), 1);
  f.Pass();
  EXPECT_EQ(f.LayoutCalls(), 1);
  EXPECT_EQ(f.StoreWrites(), 1);
  EXPECT_EQ(problems.size(), 1u);
}

}  // namespace phi_client
