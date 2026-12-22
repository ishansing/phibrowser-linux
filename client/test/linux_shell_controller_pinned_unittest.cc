// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pinned grid through the controller: what the page is told, what a
// press, a pin, an unpin and the pinned cell's menu do. Driven through the
// public interface with
// a fake store and a fake tab backend.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "client/pinned_actions.h"
#include "client/pinned_tabs.h"

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/shell_json.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class PinnedTest : public testing::Test {
 protected:
  PinnedTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100 and three tabs.
  ShellId Start() {
    if (tabs_.windows.count(100) == 0) {
      tabs_.windows[100] = ThreeTabs();
    }
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return first_;
  }
  // Switches `shell` to `space` and answers the Browser request that causes
  // (token = the number of requests so far), as `window`.
  void Visit(ShellId shell,
             const char* space,
             int64_t window,
             const char* profile = "Default") {
    const size_t before = instances_.requested_profiles.size();
    Page(shell,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    tabs_.windows[window] = ThreeTabs();
    framework_.RequestedBrowser(window, before + 1, profile);
    host_.RunTasks();
  }
  // A second Phi window (Ctrl+N): it shows the Space of the window used
  // last, with `window` as that Space's Browser.
  ShellId SecondWindow(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    const ShellId shell = framework_.ChromiumBrowser(window);
    EXPECT_NE(shell, 0);
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  void RightClickTab(ShellId shell, int tab, int x = 30, int y = 40) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":" + std::to_string(tab) +
                    ",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }
  void RightClickArea(ShellId shell, int x = 50, int y = 600) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }

  // The last "open" the overlay was told of for `shell`: its JSON, "" for none.
  std::string LastOpen(ShellId shell, const char* kind) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        return json;
      }
    }
    return "";
  }
  static uint32_t IdOf(const std::string& open) { return OverlayId(open); }
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Press(ShellId shell, const char* button, const char* text = nullptr) {
    const std::string open = LastOpen(shell, "dialog");
    ASSERT_FALSE(open.empty());
    std::string json =
        "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
        ",\"button\":\"" + button + "\"";
    if (text) {
      json += std::string(",\"text\":\"") + text + "\"";
    }
    controller_.OnOverlayMessage(shell, (json + "}").c_str());
    host_.RunTasks();
  }
  void Dismiss(ShellId shell, const char* reason, const char* kind) {
    const std::string open = LastOpen(shell, kind);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"reason\":\"" + reason + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  size_t PostsWith(ShellId shell, const std::string& needle) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  std::string LastPage(ShellId shell, const std::string& needle) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(needle) != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

// --- The grid ---------------------------------------------------------------

PinRecord Rec(const char* guid, const char* url, const char* title = "Saved") {
  PinRecord r;
  r.guid = guid;
  r.url = url;
  r.title = title;
  return r;
}

void Retag(FakeTabBackend& tabs, int64_t window, int32_t id, const char* tag) {
  for (TabItem& t : tabs.windows[window].items) {
    if (t.id == id) {
      t.tag = tag;
    }
  }
}

TEST_F(PinnedTest, ThePageGetsTheRecordsAsClosedCellsAndNoNormalChange) {
  source_.pins.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  const ShellId shell = Start();
  const std::string state = LastPage(shell, "\"pinned\"");
  ASSERT_FALSE(state.empty());
  EXPECT_NE(state.find("\"guid\":\"A\""), std::string::npos);
  EXPECT_NE(state.find("\"guid\":\"B\""), std::string::npos);
  EXPECT_NE(state.find("\"tab\":0"), std::string::npos);
}

TEST_F(PinnedTest, NoRecordsMeansAnEmptyList) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("\"pinned\":{\"items\":[]}"),
            std::string::npos);
}

TEST_F(PinnedTest, ABoundTabLeavesTheNormalListAndOpensItsCell) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  const std::string state = LastPage(shell, "\"tabs\"");
  EXPECT_EQ(state.find("\"id\":2,"), std::string::npos);
  EXPECT_NE(state.find("\"id\":1,"), std::string::npos);
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("\"tab\":2"), std::string::npos);
}

// A pinned tab alone on tab 2 (record B, in the middle of three) with the
// focus; tabs 1 and 3 are the normal list.
void FocusedPinnedTab(FakeTabBackend& tabs, std::vector<PinRecord>* records) {
  *records = {Rec("A", "https://a/"), Rec("B", "https://saved-b/"),
              Rec("C", "https://c/")};
  tabs.windows[100] = ThreeTabs();
  tabs.windows[100].items[0].active = false;
  tabs.windows[100].items[1].active = true;
  Retag(tabs, 100, 2, "B");
}

// Split with New Tab (the key) with the focus on a pinned tab alone (Mac
// splitFocusedTabWithNewTab -> makeTabNormalOpened, BrowserState+Split.swift:
// 1892-1912, 1655-1721): the tab leaves its record, which stays in its place
// as a closed cell, and goes to the top of the normal list; the new tab
// opens on its right.
TEST_F(PinnedTest, SplitWithNewTabOnAPinnedTabMakesItANormalTabFirst) {
  FocusedPinnedTab(tabs_, &source_.pins.records);
  const std::vector<PinRecord> records = source_.pins.records;
  const ShellId shell = Start();
  tabs_.calls.clear();
  source_.pins.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{
                "tag 100 2 ", "unkeep 100 2", "before 100 2 1", "open 100 ",
                "snapshot 100", "after 100 9000 2 ", "split 100 9000 2"}));
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_EQ(source_.pins.records, records);
}

// Split with Current on the normal tab 1 with the focus on a pinned tab
// alone (Mac Tab.swift:943-950): the menu offers it; the pinned tab is made a
// normal one at the top of the list, keeps the left pane, and the pressed
// tab comes right after it.
TEST_F(PinnedTest, SplitWithCurrentOnAPinnedTabMakesItANormalTabFirst) {
  FocusedPinnedTab(tabs_, &source_.pins.records);
  const std::vector<PinRecord> records = source_.pins.records;
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  EXPECT_NE(LastOpen(shell, "menu").find("\"id\":\"split_with_current\""),
            std::string::npos);
  tabs_.calls.clear();
  source_.pins.calls.clear();
  Choose(shell, "split_with_current");
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"tag 100 2 ", "unkeep 100 2",
                                      "before 100 2 1", "snapshot 100",
                                      "after 100 1 2 ", "split 100 2 1"}));
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_EQ(source_.pins.records, records);
}

// With no normal tab there is no top to go before: the end of the strip.
TEST_F(PinnedTest, SplitWithNewTabOnTheOnlyTabWhichIsPinned) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  tabs_.windows[100].items.resize(1);
  Retag(tabs_, 100, 1, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("tag 100 1 "), 1);
  EXPECT_EQ(tabs_.CountCalls("before"), 0);
  EXPECT_EQ(tabs_.CountCalls("split 100 9000 1"), 1);
}

TEST_F(PinnedTest, APressOnAClosedCellOpensItsUrlAndBindsIt) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_click\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"open 100 https://a/", "tag 100 9000 A",
                                      "keep 100 9000"}));
}

// The guids of the pinned slice `state` in their order ("A B C").
std::string OrderIn(const std::string& state) {
  std::string order;
  const std::string key = "\"guid\":\"";
  for (size_t at = state.find(key); at != std::string::npos;
       at = state.find(key, at + 1)) {
    const size_t from = at + key.size();
    order += (order.empty() ? "" : " ") +
             state.substr(from, state.find('"', from) - from);
  }
  return order;
}

std::string PinMove(const char* guid, const char* before) {
  return std::string(R"({"v":1,"type":"pin_move","guid":")") + guid +
         R"(","before_guid":")" + before + R"("})";
}

// A cell dropped at another place in the grid: one write, and every window
// that shows the records gets the new order.
TEST_F(PinnedTest, ADraggedCellMovesInTheStoreAndInEveryWindow) {
  source_.pins.records = {Rec("A", "https://a/"), Rec("B", "https://b/"),
                          Rec("C", "https://c/")};
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  source_.pins.calls.clear();
  Page(first, PinMove("A", "C"));
  EXPECT_EQ(source_.pins.calls,
            (std::vector<std::string>{"move unit A before C"}));
  EXPECT_EQ(OrderIn(LastPage(first, "\"pinned\"")), "B A C");
  EXPECT_EQ(OrderIn(LastPage(second, "\"pinned\"")), "B A C");
  Page(first, PinMove("B", ""));
  EXPECT_EQ(OrderIn(LastPage(first, "\"pinned\"")), "A C B");
}

// The page shows the dropped order until its next pinned slice: it gets one
// also when the store refused or the order is the old one.
TEST_F(PinnedTest, AMoveThatChangesNothingStillSendsThePinnedSlice) {
  source_.pins.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  const ShellId shell = Start();
  host_.posts.clear();
  Page(shell, PinMove("A", "B"));
  EXPECT_EQ(OrderIn(LastPage(shell, "\"pinned\"")), "A B");
  source_.pins.succeed = false;
  host_.posts.clear();
  Page(shell, PinMove("A", ""));
  EXPECT_EQ(OrderIn(LastPage(shell, "\"pinned\"")), "A B");
}

TEST_F(PinnedTest, AMoveOfNoCellOfTheWindowAsksTheStoreNothing) {
  source_.pins.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  const ShellId shell = Start();
  source_.pins.calls.clear();
  Page(shell, PinMove("X", "A"));
  Page(shell, PinMove("A", "X"));
  EXPECT_TRUE(source_.pins.calls.empty());
}

// A pinned tab open in another Space's Browser of this window: a press on
// its cell here moves that tab into this Browser (the page, with its
// history and scroll, instead of a fresh load of the saved URL) (issue #6).
TEST_F(PinnedTest, APressOnACellOpenInAnotherSpaceMovesItsTabHere) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_click\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
  EXPECT_EQ(tabs_.CountCalls("open 200"), 0);
}

// A live page cannot cross a profile: the press opens the saved URL here.
TEST_F(PinnedTest, APressOnACellOpenInAnotherProfileOpensItsUrlHere) {
  source_.spaces[1].profile_id = "Other";
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Visit(shell, "s2", 200, "Other");
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_click\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.CountCalls("move "), 0);
  EXPECT_EQ(tabs_.CountCalls("open 200 https://a/"), 1);
}

// A refused move leaves the press to open the saved URL, as before.
TEST_F(PinnedTest, ARefusedMoveFallsBackToOpeningItsUrl) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  tabs_.moves_succeed = false;
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_click\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
  EXPECT_EQ(tabs_.CountCalls("open 200 https://a/"), 1);
}

TEST_F(PinnedTest, APressOnAnOpenCellOnlySwitchesToItsTab) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_click\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"activate 100 2"}));
}

TEST_F(PinnedTest, ADoubleClickSendsTheBoundTabBackToTheSavedUrl) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_return\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"inplace 100 2 https://a/"}));
}

TEST_F(PinnedTest, AStaleMarkIsClearedAndTheTabStaysNormal) {
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "GONE");
  const ShellId shell = Start();
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 "), 1);
  EXPECT_NE(LastPage(shell, "\"tabs\"").find("\"id\":2,"), std::string::npos);
}

TEST_F(PinnedTest, TwoPhiWindowsOfOneProfileShowTheSameRecords) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  EXPECT_NE(LastPage(first, "\"pinned\"").find("\"guid\":\"A\""),
            std::string::npos);
  EXPECT_NE(LastPage(second, "\"pinned\"").find("\"guid\":\"A\""),
            std::string::npos);
}

TEST_F(PinnedTest, ASecondWindowDecidesForItselfWhetherACellIsOpen) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  Start();
  const ShellId second = SecondWindow(200);
  EXPECT_NE(LastPage(second, "\"pinned\"").find("\"tab\":0"),
            std::string::npos);
}

// --- Pin and Unpin from the menus --------------------------------------------

TEST_F(PinnedTest, PinInTheTabMenuMakesARecordAndMarksTheTab) {
  const ShellId shell = Start();
  tabs_.calls.clear();
  RightClickTab(shell, 2);
  EXPECT_NE(LastOpen(shell, "menu").find("\"id\":\"pin\""), std::string::npos);
  Choose(shell, "pin");
  ASSERT_EQ(source_.pins.records.size(), 1u);
  EXPECT_EQ(source_.pins.records[0].url, "https://two/");
  EXPECT_EQ(tabs_.CountCalls("tag 100 2 G1"), 1);
}

// The menu's command is the one path to Pin; a tab that was
// split while the menu was open is not pinned.
TEST_F(PinnedTest, PinOfATabSplitMeanwhileDoesNothing) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[1].split_id = "s1";
  tabs.items[2].split_id = "s1";
  tabs_.windows[100] = tabs;
  ViewOf view(100, tabs);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kSplits);
  tabs_.calls.clear();
  Choose(shell, "pin");
  EXPECT_TRUE(source_.pins.records.empty());
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
}

// The split's menu pins both panes as one unit (Mac
// Tab+Sidebar.swift:79-87, BrowserState+Split.swift:1223-1285).
TEST_F(PinnedTest, PinSplitInTheSplitsMenuPinsBothPanesAsAPair) {
  const ShellId shell = Start();
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[1].split_id = "s1";
  tabs.items[2].split_id = "s1";
  TabSplit split;
  split.id = "s1";
  split.tabs = {tabs.items[1].id, tabs.items[2].id};
  tabs.splits = {split};
  tabs_.windows[100] = tabs;
  ViewOf view(100, tabs);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kSplits);
  tabs_.calls.clear();
  RightClickTab(shell, tabs.items[1].id);
  EXPECT_NE(LastOpen(shell, "menu").find("\"id\":\"pin_split\""),
            std::string::npos);
  Choose(shell, "pin_split");
  ASSERT_EQ(source_.pins.records.size(), 2u);
  EXPECT_EQ(source_.pins.records[0].url, tabs.items[1].url);
  EXPECT_EQ(source_.pins.records[0].unit,
            (std::vector<std::string>{"G1", "G2"}));
  EXPECT_EQ(source_.pins.records[1].unit,
            (std::vector<std::string>{"G1", "G2"}));
  EXPECT_EQ(
      tabs_.CountCalls("tag 100 " + std::to_string(tabs.items[1].id) + " G1"),
      1);
  EXPECT_EQ(
      tabs_.CountCalls("tag 100 " + std::to_string(tabs.items[2].id) + " G2"),
      1);
}

// A live pinned pair on tabs 2 and 3 (records A and B, "A" active) or a
// pinned split of four (tabs 2, 3, 4, 5); tab 1 is the normal list.
void LivePinnedSplit(FakeTabBackend& tabs,
                     std::vector<PinRecord>* records,
                     int panes = 2) {
  TabsSnapshot snapshot = ThreeTabs();
  for (int32_t id = 4; id <= panes + 1; ++id) {
    TabItem tab;
    tab.id = id;
    tab.url = "https://t" + std::to_string(id) + "/";
    snapshot.items.push_back(tab);
  }
  TabSplit split;
  split.id = "s1";
  std::vector<std::string> guids;
  guids.reserve(static_cast<size_t>(panes));
  for (int i = 0; i < panes; ++i) {
    guids.emplace_back(1, static_cast<char>('A' + i));
  }
  records->clear();
  for (int i = 0; i < panes; ++i) {
    TabItem& tab = snapshot.items[static_cast<size_t>(i) + 1];
    tab.split_id = "s1";
    tab.tag = guids[static_cast<size_t>(i)];
    split.tabs.push_back(tab.id);
    PinRecord record =
        Rec(guids[static_cast<size_t>(i)].c_str(),
            ("https://saved-" + guids[static_cast<size_t>(i)] + "/").c_str());
    record.unit = guids;
    record.layout = "vertical";
    records->push_back(record);
  }
  snapshot.items[0].active = false;
  snapshot.items[1].active = true;
  snapshot.splits = {split};
  tabs.windows[100] = snapshot;
}

// The guids of each item of the pinned slice in `state`, the item's own then
// its further panes', in the order the page draws them.
std::vector<std::vector<std::string>> PinnedItems(const std::string& state) {
  std::vector<std::vector<std::string>> items;
  const std::optional<base::Value> slice = StateSlice(state, "pinned");
  const base::ListValue* list =
      slice && slice->is_dict() ? slice->GetDict().FindList("items") : nullptr;
  if (!list) {
    return items;
  }
  for (const base::Value& item : *list) {
    std::vector<std::string> guids = {*item.GetDict().FindString("guid")};
    if (const base::ListValue* panes = item.GetDict().FindList("panes")) {
      for (const base::Value& pane : *panes) {
        guids.push_back(*pane.GetDict().FindString("guid"));
      }
    }
    items.push_back(std::move(guids));
  }
  return items;
}

// The order of a pinned split's icons (Mac PinnedTabViewController.swift:
// 778-788): the live split's panes while it is made of every pane of the
// record, the stored order otherwise. Nothing is written to the records.
TEST_F(PinnedTest, APinnedSplitsIconsFollowTheLivePanesWhileAllAreOpen) {
  using Items = std::vector<std::vector<std::string>>;
  LivePinnedSplit(tabs_, &source_.pins.records, 3);  // Tabs 2, 3, 4.
  const std::vector<PinRecord> records = source_.pins.records;
  const ShellId shell = Start();
  EXPECT_EQ(PinnedItems(LastPage(shell, "\"pinned\"")),
            (Items{{"A", "B", "C"}}));
  const auto changed = [this](const TabsSnapshot& now) {
    tabs_.windows[100] = now;
    ViewOf view(100, now);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kSplits);
    host_.RunTasks();
  };
  // The last pane goes first: only the order changed, and the page is told.
  TabsSnapshot now = tabs_.windows[100];
  std::rotate(now.items.begin() + 1, now.items.begin() + 3, now.items.end());
  now.splits[0].tabs = {4, 2, 3};
  changed(now);
  EXPECT_EQ(PinnedItems(LastPage(shell, "\"pinned\"")),
            (Items{{"C", "A", "B"}}));
  // A tab that is no pane of the record joins the split: not the record's
  // split as a whole, so the stored order.
  TabsSnapshot joined = now;
  joined.items[0].split_id = "s1";
  joined.splits[0].tabs = {1, 4, 2, 3};
  changed(joined);
  EXPECT_EQ(PinnedItems(LastPage(shell, "\"pinned\"")),
            (Items{{"A", "B", "C"}}));
  // The middle pane closes: the stored order, that pane in its place.
  now.items.erase(now.items.begin() + 2);  // Tab 2, record A.
  now.splits[0].tabs = {4, 3};
  changed(now);
  EXPECT_EQ(PinnedItems(LastPage(shell, "\"pinned\"")),
            (Items{{"A", "B", "C"}}));
  EXPECT_EQ(source_.pins.records, records);
}

// The focus on the one open pane of a pinned split whose other pane is
// closed: Mac counts the tab as a pane of a split (splitMembership,
// Tab.swift:993-1002), so no tab pairs with it; the menu offers Open as
// Split, and neither command takes the tab out of its record.
TEST_F(PinnedTest, TheOnlyOpenPaneOfAPinnedSplitIsNoPinnedTabAlone) {
  LivePinnedSplit(tabs_, &source_.pins.records);  // Tabs 2 and 3.
  TabsSnapshot& now = tabs_.windows[100];
  now.items.erase(now.items.begin() + 2);
  now.items[1].split_id.clear();
  now.splits.clear();
  ASSERT_TRUE(now.items[1].active);
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  const std::string menu = LastOpen(shell, "menu");
  EXPECT_EQ(menu.find("\"id\":\"split_with_current\""), std::string::npos);
  EXPECT_NE(menu.find("\"id\":\"open_as_split\""), std::string::npos);
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
  EXPECT_EQ(tabs_.CountCalls("split"), 0);
}

// Split with New Tab (the key) with the focus in a live pinned pair (Mac
// openNewTabIntoSplit -> makeSplitNormalOpened, BrowserState+Split.swift:
// 2010-2014, 1692-1760): a closed unit of the saved pages is created in the
// old place, the unit goes, the pair moves before the first normal tab, then
// the new tab joins the split right after the focused pane.
TEST_F(PinnedTest, SplitWithNewTabInALivePinnedSplitFreesItFirst) {
  LivePinnedSplit(tabs_, &source_.pins.records);
  const ShellId shell = Start();
  tabs_.calls.clear();
  source_.pins.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_EQ(source_.pins.calls,
            (std::vector<std::string>{
                "unit Default default-space vertical https://saved-A/ "
                "https://saved-B/ at 0",
                "remove unit A"}));
  // The fake keeps the marks in its list, so the refresh after clears them
  // again as orphans; the first calls are the freeing.
  ASSERT_GE(tabs_.calls.size(), 5u);
  EXPECT_EQ(
      std::vector<std::string>(tabs_.calls.begin(), tabs_.calls.begin() + 5),
      (std::vector<std::string>{"tag 100 2 ", "unkeep 100 2", "tag 100 3 ",
                                "unkeep 100 3", "before 100 2 1"}));
  ASSERT_GE(tabs_.calls.size(), 2u);
  EXPECT_EQ(tabs_.calls[tabs_.calls.size() - 2], "open 100 ");
  EXPECT_EQ(tabs_.calls.back(), "join 100 s1 9000 1");
}

// Split with Current on the normal tab 1 with the focus in the live pinned
// pair: the menu offers it (Mac Tab.swift:894-900), and the tab joins after
// the pinned split is freed (addTabToSplit, BrowserState+Split.swift:1070).
TEST_F(PinnedTest, SplitWithCurrentIntoALivePinnedSplitFreesItFirst) {
  LivePinnedSplit(tabs_, &source_.pins.records);
  const ShellId shell = Start();
  tabs_.calls.clear();
  source_.pins.calls.clear();
  RightClickTab(shell, 1);
  EXPECT_NE(LastOpen(shell, "menu").find("\"id\":\"split_with_current\""),
            std::string::npos);
  Choose(shell, "split_with_current");
  EXPECT_EQ(source_.pins.calls.size(), 2u);
  EXPECT_EQ(tabs_.CountCalls("before 100 2 1"), 1);
  EXPECT_EQ(tabs_.CountCalls("join 100 s1 1 1"), 1);
}

// The store refuses the delete: the split stays pinned and no pane is added
// (Mac :1711-1712).
TEST_F(PinnedTest, SplitWithNewTabInAPinnedSplitThatCannotBeFreedAddsNothing) {
  LivePinnedSplit(tabs_, &source_.pins.records);
  source_.pins.succeed = false;
  const ShellId shell = Start();
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
  EXPECT_EQ(tabs_.CountCalls("join"), 0);
  EXPECT_EQ(tabs_.CountCalls("before"), 0);
}

// A pinned split of four has no room (Mac SplitGroup.canAddPane,
// BrowserState+Split.swift:111, :138): neither command is offered.
TEST_F(PinnedTest, APinnedSplitOfFourOffersNeitherCommand) {
  LivePinnedSplit(tabs_, &source_.pins.records, 4);
  const ShellId shell = Start();
  tabs_.calls.clear();
  source_.pins.calls.clear();
  RightClickTab(shell, 1);
  EXPECT_EQ(LastOpen(shell, "menu").find("split_with_current"),
            std::string::npos);
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0xDC,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
  host_.RunTasks();
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
}

TEST_F(PinnedTest, PinWhenTheStoreRefusesMarksNothing) {
  const ShellId shell = Start();
  source_.pins.succeed = false;
  tabs_.calls.clear();
  RightClickTab(shell, 2);
  Choose(shell, "pin");
  EXPECT_EQ(tabs_.CountCalls("tag"), 0);
}

TEST_F(PinnedTest, ARightClickOnACellOpensItsMenu) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"id\":\"unpin\""), std::string::npos);
  EXPECT_EQ(open.find("\"id\":\"close\""), std::string::npos);  // Not open.
  EXPECT_NE(open.find("\"id\":\"replace_saved_url\""), std::string::npos);
}

TEST_F(PinnedTest, UnpinOfAnOpenCellFreesTheTabEverywhere) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  tabs_.calls.clear();
  Page(first, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(first, "unpin");
  EXPECT_TRUE(source_.pins.records.empty());
  // Cleared (a stale snapshot may make the orphan rule repeat it).
  EXPECT_GE(tabs_.CountCalls("tag 100 2 "), 1);
  EXPECT_EQ(tabs_.windows[100].items[1].tag, "");
  EXPECT_NE(LastPage(second, "\"pinned\"").find("\"items\":[]"),
            std::string::npos);
}

// Mac toggleTabPinStatus (BrowserState.swift:6724,
// placeAtNewTabPosition): an unpinned tab goes where new tabs open. With
// "At the top" it goes before the first normal tab (tab
// 1; the pinned tab 2 is not in the normal list).
TEST_F(PinnedTest, AtTheTopAnUnpinnedTabGoesBeforeTheFirstNormalTab) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "unpin");
  EXPECT_TRUE(source_.pins.records.empty());
  EXPECT_EQ(tabs_.CountCalls("before 100 2 1"), 1);
  EXPECT_EQ(tabs_.CountCalls("toend "), 0);
}

TEST_F(PinnedTest, AtTheBottomAnUnpinnedTabGoesToTheEnd) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "unpin");
  EXPECT_EQ(tabs_.CountCalls("toend 100 2"), 1);
  EXPECT_EQ(tabs_.CountCalls("before "), 0);
}

TEST_F(PinnedTest, CloseOthersFromACellClosesTheNormalTabsOnly) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  tabs_.calls.clear();
  Choose(shell, "close_others");
  EXPECT_EQ(tabs_.calls,
            (std::vector<std::string>{"close 100 1", "close 100 3"}));
}

TEST_F(PinnedTest, CloseOfAnOpenCellClosesThePageAndKeepsTheRecord) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  tabs_.calls.clear();
  Choose(shell, "close");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"close 100 2"}));
  EXPECT_EQ(source_.pins.records.size(), 1u);
}

// A middle press on a cell (Mac PinnedTabItem.swift:149-157, :268-273 ->
// BrowserState.swift:1514-1523 closeOpenPinnedTab): what the menu's Close
// does; a cell with nothing open does nothing.
TEST_F(PinnedTest, AMiddlePressClosesTheCellsPageAndKeepsTheRecord) {
  source_.pins.records = {Rec("A", "https://a/"), Rec("B", "https://b/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  source_.pins.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_close\",\"guid\":\"A\"}");
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"close 100 2"}));
  tabs_.calls.clear();
  Page(shell, "{\"v\":1,\"type\":\"pin_close\",\"guid\":\"B\"}");
  EXPECT_TRUE(tabs_.calls.empty());
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_EQ(source_.pins.records.size(), 2u);
}

// Change Icon... asks the page for the cell's box, the
// answer opens the picker in the overlay, a press on an icon is stored, and
// Reset Icon puts the page's own icon back.
TEST_F(PinnedTest, ChangeIconAsksThePageOpensThePickerAndTheChoiceIsStored) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "pin_change_icon");
  EXPECT_EQ(PostsWith(shell, "open_pin_icon_picker"), 1u);
  const std::string answer =
      "{\"v\":1,\"type\":\"pin_icon_picker\",\"guid\":\"A\",\"x\":8,\"y\":70,"
      "\"width\":36,\"height\":36,\"view_width\":1000,\"view_height\":700}";
  Page(shell, answer);
  const std::string open = LastOpen(shell, "icon_picker");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"reset\":true"), std::string::npos);
  EXPECT_EQ(PostsWith(shell, MakePinIconPickerStateMessage("A", true)), 1u);
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"phi:phi-icon-mail\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_EQ(source_.pins.records[0].icon, "phi:phi-icon-mail");
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("phi:phi-icon-mail"),
            std::string::npos);
  EXPECT_EQ(PostsWith(shell, MakePinIconPickerStateMessage("A", false)), 1u);
  // The reset.
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "pin_change_icon");
  Page(shell, answer);
  const std::string again = LastOpen(shell, "icon_picker");
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"button\",\"id\":" +
              std::to_string(IdOf(again)) + ",\"button\":\"reset\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_EQ(source_.pins.records[0].icon, "");
}

// Edit Pinned Tab > Edit... opens the editor with the
// record's title and its SAVED address (Mac Tab+Sidebar.swift:740-753), in
// Mac's .pin texts (EditPinnedTabView.swift:502, :551, :739, the URL label,
// titlePlaceholder, :786, :795); Save stores and loads in place.
TEST_F(PinnedTest, EditOpensTheEditorWithTheSavedAddressAndSaveStoresIt) {
  source_.pins.records = {Rec("A", "https://a/", "Saved A")};
  tabs_.windows[100] = ThreeTabs("https://a/moved-on");
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "edit_pinned_item");
  const std::string open = LastOpen(shell, "editor");
  ASSERT_FALSE(open.empty());
  EditorSpec expected;
  expected.icon_url = "https://a/";
  expected.title = "Edit Pinned Tab";
  expected.subtitle = "Edit the name and address for this pinned tab.";
  EditorPane pane;
  pane.name = "Saved A";
  pane.url = "https://a/";
  pane.name_label = "Name";
  pane.url_label = "URL";
  pane.name_placeholder = "Tab Name";
  pane.url_placeholder = "https://example.com";
  expected.panes = {pane};
  expected.cancel = "Cancel";
  expected.save = "Save";
  EXPECT_EQ(open, MakeOverlayOpenEditor(IdOf(open), expected));
  tabs_.calls.clear();
  controller_.OnOverlayMessage(
      shell,
      ("{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
       ",\"button\":\"save\",\"panes\":[{\"name\":\"Mail\","
       "\"url\":\"127.0.0.1:8000/c.html\"}]}")
          .c_str());
  host_.RunTasks();
  EXPECT_EQ(source_.pins.records[0].title, "Mail");
  EXPECT_EQ(source_.pins.records[0].url, "https://127.0.0.1:8000/c.html");
  EXPECT_EQ(tabs_.CountCalls("inplace 100 2 https://127.0.0.1:8000/c.html"), 1);
}

TEST_F(PinnedTest, EscapeInTheEditorChangesNothing) {
  source_.pins.records = {Rec("A", "https://a/", "Saved A")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "edit_pinned_item");
  tabs_.calls.clear();
  Dismiss(shell, "escape", "editor");
  EXPECT_EQ(source_.pins.records[0].title, "Saved A");
  EXPECT_EQ(source_.pins.records[0].url, "https://a/");
  EXPECT_TRUE(tabs_.calls.empty());
}

// Mac Tab.swift:535-538: a pinned record's title wins over "History" for
// its bound tab on the History route; without one the cell says "History".
TEST_F(PinnedTest, ABoundHistoryTabKeepsTheRecordsTitle) {
  source_.pins.records = {Rec("A", "chrome://history/", "Saved"),
                          Rec("B", "chrome://history/", "")};
  tabs_.windows[100] = ThreeTabs();
  for (TabItem& item : tabs_.windows[100].items) {
    if (item.id != 1) {
      item.url = "chrome://history/";
      item.visible_url = "chrome://history/";
    }
  }
  Retag(tabs_, 100, 2, "A");
  Retag(tabs_, 100, 3, "B");
  const ShellId shell = Start();
  const std::string pinned = LastPage(shell, "\"pinned\"");
  const std::optional<base::Value> slice = StateSlice(pinned, "pinned");
  if (!slice || !slice->is_dict()) {
    FAIL() << pinned;
  }
  const base::ListValue* items = slice->GetDict().FindList("items");
  ASSERT_TRUE(items && items->size() == 2u) << pinned;
  const std::string* guids[] = {(*items)[0].GetDict().FindString("guid"),
                                (*items)[1].GetDict().FindString("guid")};
  const std::string* titles[] = {(*items)[0].GetDict().FindString("title"),
                                 (*items)[1].GetDict().FindString("title")};
  ASSERT_TRUE(guids[0] && guids[1] && titles[0] && titles[1]) << pinned;
  EXPECT_EQ("A", *guids[0]);
  EXPECT_EQ("Saved", *titles[0]);
  EXPECT_EQ("B", *guids[1]);
  EXPECT_EQ("History", *titles[1]);
}

// Mac storedTitle ?? title (Tab+Sidebar.swift:740): a record without a
// title opens with the open page's, as its cell shows it.
TEST_F(PinnedTest, TheEditorOfARecordWithoutATitleShowsThePagesTitle) {
  source_.pins.records = {Rec("A", "https://a/", "")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "edit_pinned_item");
  EXPECT_NE(LastOpen(shell, "editor").find("\"name\":\"T2\""),
            std::string::npos);
}

// The editor shows a chrome:// address as phi:// (Mac EV:393-399).
TEST_F(PinnedTest, TheEditorShowsAChromePageAsPhi) {
  source_.pins.records = {Rec("A", "chrome://version/", "Version")};
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"pin_menu\",\"guid\":\"A\",\"x\":9,\"y\":8}");
  Choose(shell, "edit_pinned_item");
  EXPECT_NE(LastOpen(shell, "editor").find("\"url\":\"phi://version/\""),
            std::string::npos);
}

// The page no longer sends pin_icon, and the client no longer reads it.
TEST_F(PinnedTest, ThePagesOldPinIconActionDoesNothing) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  Page(shell,
       "{\"v\":1,\"type\":\"pin_icon\",\"guid\":\"A\",\"icon\":\"phi:phi-icon-"
       "mail\"}");
  EXPECT_EQ(source_.pins.records[0].icon, "");
}

TEST_F(PinnedTest, CtrlTabCyclesThroughBoundTabsToo) {
  source_.pins.records = {Rec("A", "https://a/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  const ShellId shell = Start();
  tabs_.calls.clear();
  bool handled = false;
  controller_.OnShellKey(shell, 100, kVkPageDown, phi_framework::kShellKeyCtrl,
                         &handled);
  host_.RunTasks();
  EXPECT_EQ(tabs_.calls, (std::vector<std::string>{"activate 100 2"}));
}

// --- The cell's own icon -----------------------------------------------------

class SinkText : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

TEST_F(PinnedTest, AStoredFaviconIsServedAsAPngAndNamedInTheSlice) {
  source_.pins.records = {Rec("A", "https://a/")};
  source_.pins.favicons["A"] = SolidFavicon(16, 16, 10);
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  const std::string slice = LastPage(shell, "\"pinned\"");
  const size_t at = slice.find("\"stored\":");
  ASSERT_NE(at, std::string::npos);
  const std::string rev = std::to_string(std::stoul(slice.substr(at + 9)));
  EXPECT_NE(rev, "0");
  SinkText sink;
  bool found = false;
  controller_.GetShellResource(("/pinfavicon/A/" + rev + ".png").c_str(), &sink,
                               &found);
  EXPECT_TRUE(found);
  EXPECT_EQ(sink.text.substr(1, 3), "PNG");
}

TEST_F(PinnedTest, ARecordWithoutAnIconHasNoResource) {
  source_.pins.records = {Rec("A", "https://a/")};
  Start();
  SinkText sink;
  bool found = true;
  controller_.GetShellResource("/pinfavicon/A/1.png", &sink, &found);
  EXPECT_FALSE(found);
  controller_.GetShellResource("/pinfavicon/NOPE/1.png", &sink, &found);
  EXPECT_FALSE(found);
}

TEST_F(PinnedTest, TheOpenPagesFaviconIsKeptInTheRecord) {
  source_.pins.records = {Rec("A", "https://two/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  tabs_.favicons[2] = SolidFavicon(16, 16, 33);
  const ShellId shell = Start();
  (void)shell;
  ASSERT_EQ(source_.pins.favicons.count("A"), 1u);
  EXPECT_EQ(source_.pins.favicons["A"].bgra, SolidFavicon(16, 16, 33).bgra);
}

TEST_F(PinnedTest, OnlyTheCurrentRevisionOfAnIconIsServed) {
  source_.pins.records = {Rec("A", "https://a/")};
  source_.pins.favicons["A"] = SolidFavicon(16, 16, 10);
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  const std::string slice = LastPage(shell, "\"pinned\"");
  const std::string rev =
      std::to_string(std::stoul(slice.substr(slice.find("\"stored\":") + 9)));
  SinkText sink;
  bool found = true;
  controller_.GetShellResource(
      ("/pinfavicon/A/" + std::to_string(std::stoul(rev) + 1) + ".png").c_str(),
      &sink, &found);
  EXPECT_FALSE(found);
  found = false;
  controller_.GetShellResource(("/pinfavicon/A/" + rev + ".png").c_str(), &sink,
                               &found);
  EXPECT_TRUE(found);
}

TEST_F(PinnedTest, TheFetchedIconArrivesWithTheReadyEventNotWithOrdinarySends) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  // Ordinary state changes before the favicon has landed ask nothing more.
  const int asked = tabs_.CountCalls("favurl");
  for (int i = 0; i < 4; ++i) {
    TabsSnapshot changed =
        ThreeTabs(("https://two/" + std::to_string(i)).c_str());
    ViewOf view(100, changed);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kNavigation);
  }
  EXPECT_EQ(tabs_.CountCalls("favurl"), asked);
  EXPECT_NE(LastPage(shell, "\"pinned\"").find("\"stored\":0"),
            std::string::npos);
  // The fetch lands.
  tabs_.url_favicons["https://a/"] = SolidFavicon(16, 16, 50);
  ViewOf ready(100, ThreeTabs());
  controller_.OnWindowChanged(ready.view,
                              phi_framework::WindowChangeReason::kFaviconReady);
  const std::string slice = LastPage(shell, "\"pinned\"");
  EXPECT_EQ(slice.find("\"stored\":0"), std::string::npos);
}

TEST_F(PinnedTest, AStoredIconsRefreshReachesThePage) {
  source_.pins.records = {Rec("A", "https://a/")};
  source_.pins.favicons["A"] = SolidFavicon(16, 16, 10);
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  const std::string before = LastPage(shell, "\"pinned\"");
  ASSERT_GT(tabs_.stored_favicon_request, 0);
  const FaviconBitmap fresh = SolidFavicon(32, 32, 50);
  controller_.OnStoredFaviconReply(tabs_.stored_favicon_request,
                                   fresh.bgra.data(), fresh.width,
                                   fresh.height);
  EXPECT_NE(LastPage(shell, "\"pinned\""), before);
  EXPECT_EQ(source_.pins.favicons["A"].bgra, fresh.bgra);
  // A miss and an answer no one asked for are harmless.
  controller_.OnStoredFaviconReply(99, nullptr, 0, 0);
}

TEST_F(PinnedTest, TwoPhiWindowsWithTheRecordOpenWriteItsIconOnce) {
  source_.pins.records = {Rec("A", "https://two/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  tabs_.favicons[2] = SolidFavicon(16, 16, 33);
  Start();
  tabs_.windows[200] = ThreeTabs();
  Retag(tabs_, 200, 2, "A");
  SecondWindow(200);
  EXPECT_EQ(std::count(source_.pins.calls.begin(), source_.pins.calls.end(),
                       "favicon A"),
            1);
}

TEST_F(PinnedTest, ABulkChangeMayCarryTheReadyAndAsksAgain) {
  source_.pins.records = {Rec("A", "https://a/")};
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  tabs_.url_favicons["https://a/"] = SolidFavicon(16, 16, 50);
  ViewOf bulk(100, ThreeTabs());
  controller_.OnWindowChanged(bulk.view,
                              phi_framework::WindowChangeReason::kBulk);
  EXPECT_EQ(LastPage(shell, "\"pinned\"").find("\"stored\":0"),
            std::string::npos);
}

// The revision is an unsigned 32-bit hash: about half of all icons have one
// above INT32_MAX, and those must be served too.
uint8_t SeedWithAHighRevision() {
  for (int seed = 0; seed < 256; ++seed) {
    FakeTabBackend backend;
    FakePinStore store;
    PinnedActions actions(&backend, &store);
    store.records = {Rec("A", "https://a/")};
    store.favicons["A"] = SolidFavicon(16, 16, static_cast<uint8_t>(seed));
    PinnedActions::Where where;
    where.instance = 7;
    if (actions.View(where, {}).cells[0].stored >= 0x80000000u) {
      return static_cast<uint8_t>(seed);
    }
  }
  ADD_FAILURE() << "no pixels with a revision above INT32_MAX";
  return 0;
}

TEST_F(PinnedTest, AnIconWhoseRevisionIsAbove2To31IsServedToo) {
  source_.pins.records = {Rec("A", "https://a/")};
  source_.pins.favicons["A"] = SolidFavicon(16, 16, SeedWithAHighRevision());
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  const std::string slice = LastPage(shell, "\"pinned\"");
  const std::string rev =
      std::to_string(std::stoull(slice.substr(slice.find("\"stored\":") + 9)));
  ASSERT_GE(std::stoull(rev), 0x80000000ull);
  SinkText sink;
  bool found = false;
  controller_.GetShellResource(("/pinfavicon/A/" + rev + ".png").c_str(), &sink,
                               &found);
  EXPECT_TRUE(found);
}

// "Keep pinned tabs loaded" (Mac Tab.swift:381-388):
// a change reaches the tabs of every Phi window at once.
TEST_F(PinnedTest, TheKeepLoadedSettingReachesEveryPhiWindowAtOnce) {
  source_.pins.records = {Rec("A", "https://two/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  Start();
  SecondWindow(200);  // Gives Browser 200 its tabs.
  Retag(tabs_, 200, 2, "A");
  ViewOf shown(200, tabs_.windows[200]);
  controller_.OnWindowChanged(shown.view,
                              phi_framework::WindowChangeReason::kBulk);
  tabs_.calls.clear();
  controller_.SetKeepPinnedTabsLoaded(false);
  EXPECT_EQ(tabs_.CountCalls("unkeep"), 2);
  controller_.SetKeepPinnedTabsLoaded(true);
  EXPECT_EQ(tabs_.CountCalls("keep"), 2);
}

// The value is told at start, before the pinned grid's models exist.
TEST_F(PinnedTest, TheKeepLoadedSettingToldBeforeTheFirstWindowHolds) {
  source_.pins.records = {Rec("A", "https://two/")};
  tabs_.windows[100] = ThreeTabs();
  Retag(tabs_, 100, 2, "A");
  controller_.SetKeepPinnedTabsLoaded(false);
  Start();
  EXPECT_EQ(tabs_.CountCalls("keep"), 0);
}

}  // namespace
}  // namespace phi_client
