// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A tab of the user's own Space an agent drives wears the mask and the pill.
// Mac
// phibrowser-mac f616b194: WebContentViewController.swift:4157-4319 (WCV),
// AgentUserSpaceDriveRegistry.swift (REG), SpaceSessionController+
// Actions.swift:341-357 and CommandDispatcher.swift:205-210 (Back, Forward,
// Home).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_drive_table.h"
#include "client/overlay_port.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kAlt;
using incognito_space_test::kVkLeft;
using incognito_space_test::kVkRight;
using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int64_t kSession = 41;
constexpr int32_t kVkHome = 0x24;
constexpr int32_t kVkBrowserBack = 0xA6;
constexpr int32_t kVkBrowserForward = 0xA7;
constexpr int32_t kVkBrowserHome = 0xAC;

// The table's port: the clock stands still and nothing runs until a test
// moves it (Elapse).
class StillPort : public AgentDriveTablePort {
 public:
  void SetUserReclaimedTabs(const std::vector<int32_t>& tabs) override {
    reclaimed = tabs;
  }
  bool PostDelayed(int, std::function<void()> task) override {
    due.push_back(std::move(task));
    return true;
  }
  int64_t NowMs() override { return now; }
  void Log(const std::string&) override {}
  // `ms` pass and every posted task runs once.
  void Elapse(int64_t ms) {
    now += ms;
    std::vector<std::function<void()>> tasks;
    tasks.swap(due);
    for (auto& task : tasks) {
      task();
    }
  }

  std::vector<int32_t> reclaimed;
  std::vector<std::function<void()>> due;
  int64_t now = 1000;
};

class UserTabCoverControllerTest : public IncognitoSpaceTest {
 protected:
  UserTabCoverControllerTest() { controller_.SetAgentDrives(&table_); }

  // The first window with its content area laid out.
  void Open(const TabsSnapshot& tabs = ThreeTabs()) {
    Start();
    Page(first_,
         "{\"v\":1,\"type\":\"content_rect\",\"x\":260,\"y\":0,\"width\":"
         "1020,\"height\":800}");
    Change(tabs);
  }
  // The framework reports the agent drove `tab` of Browser 100.
  void Drive(int32_t tab) {
    table_.OnDrove(tab, 100, kSession);
    host_.RunTasks();
  }
  // Browser 100's tabs change as the framework says it.
  void Change(const TabsSnapshot& tabs) {
    tabs_.windows[100] = tabs;
    ViewOf view(100, tabs);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kBulk);
    host_.RunTasks();
  }
  // The id of the open item of `kind` the page was last told of, 0 when it
  // was closed since or never opened.
  uint32_t Shown(const char* kind) {
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.shell != first_) {
        continue;
      }
      const std::string& json = post.json;
      if (json.find(std::string("\"kind\":\"") + kind + "\"") !=
          std::string::npos) {
        id = OverlayId(json);
      } else if (id != 0 && IsOverlayClose(json, id)) {
        id = 0;
      }
    }
    return id;
  }
  // The last pill the page was told of.
  // The last fog the page was told of.
  std::string LastFog() {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      if (port_.posts[i].json.find("\"kind\":\"fog\"") != std::string::npos) {
        return port_.posts[i].json;
      }
    }
    return "";
  }
  std::string LastPill() {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      if (port_.posts[i].json.find("\"kind\":\"agent_pill\"") !=
          std::string::npos) {
        return port_.posts[i].json;
      }
    }
    return "";
  }
  void PressPill(const char* button) {
    controller_.OnOverlayMessage(
        first_, ("{\"v\":1,\"type\":\"button\",\"id\":" +
                 std::to_string(Shown("agent_pill")) + ",\"button\":\"" +
                 button + "\"}")
                    .c_str());
    // The press, then the refresh the table's notice posts.
    host_.RunTasks();
    host_.RunTasks();
  }
  bool Handled(int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(first_, 100, vk, modifiers, &handled);
    host_.RunTasks();
    return handled;
  }
  // Tabs 1 and 2 split side by side, `active` focused, tab 3 alone.
  static TabsSnapshot Split(int32_t active) {
    TabsSnapshot tabs = ThreeTabs();
    tabs.items[0].split_id = "s1";
    tabs.items[1].split_id = "s1";
    for (TabItem& item : tabs.items) {
      item.active = item.id == active;
    }
    TabSplit split;
    split.id = "s1";
    split.tabs = {1, 2};
    tabs.splits = {split};
    return tabs;
  }
  // The tab objects of the last tabs slice posted to `shell`, each "{...}"
  // up to its closing brace; empty when none was posted.
  std::vector<std::string> LastTabRows(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::optional<base::Value> tabs =
          host_.posts[i].shell == shell
              ? StateSlice(host_.posts[i].json, "tabs")
              : std::nullopt;
      const base::ListValue* items =
          tabs && tabs->is_dict() ? tabs->GetDict().FindList("items") : nullptr;
      if (!items) {
        continue;
      }
      // Each row as compact JSON with sorted keys.
      std::vector<std::string> rows;
      for (const base::Value& row : *items) {
        rows.push_back(Canonical(row));
      }
      return rows;
    }
    return {};
  }
  // The focus calls of the fake's log, without its page posts (the rows'
  // agent badges are posted on the same notice).
  std::vector<std::string> FocusCalls() const {
    std::vector<std::string> calls;
    for (const std::string& entry : host_.focus_log) {
      if (entry != "post") {
        calls.push_back(entry);
      }
    }
    return calls;
  }
  // The ids of the rows of the last tabs slice that carry the agent mark.
  std::vector<int32_t> Badged(ShellId shell) {
    std::vector<int32_t> ids;
    for (const std::string& row : LastTabRows(shell)) {
      const std::optional<base::DictValue> read =
          base::JSONReader::ReadDict(row, base::JSON_PARSE_RFC);
      if (read && read->FindBool("agent") == true) {
        ids.push_back(read->FindInt("id").value_or(-1));
      }
    }
    return ids;
  }
  static TabsSnapshot Active(int32_t tab) {
    TabsSnapshot tabs = ThreeTabs();
    for (TabItem& item : tabs.items) {
      item.active = item.id == tab;
    }
    return tabs;
  }

  StillPort table_port_;
  AgentDriveTable table_{table_port_};
};

// WCV:4279-4289, :4188-4196, :4227-4229: the shown tab the agent drives
// wears the mask over the content area, with the keyboard (it is the
// focused tab, :4317-4318), and the pill offering Take control.
TEST_F(UserTabCoverControllerTest, TheDrivenShownTabWearsTheMaskAndThePill) {
  Open();
  EXPECT_EQ(Shown("fog"), 0u);
  Drive(1);
  EXPECT_NE(Shown("fog"), 0u);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{260, 0, 1020, 800}}));
  EXPECT_TRUE(port_.shows.back().focus);
  ASSERT_NE(Shown("agent_pill"), 0u);
  EXPECT_NE(LastPill().find("\"caption\":\"An agent is using this tab"),
            std::string::npos)
      << LastPill();
  EXPECT_NE(LastPill().find("\"user\":false"), std::string::npos);
  // No task named an agent: the generic name (WCV:4234-4236).
  EXPECT_NE(LastPill().find("\"name\":\"Code agent\""), std::string::npos);
}

// Mac mounts per shown tab: a driven tab in the background draws nothing,
// wears the mask when the user switches to it and not after switching away.
TEST_F(UserTabCoverControllerTest, ADrivenTabNotShownDrawsNothingUntilShown) {
  Open();
  Drive(2);
  EXPECT_EQ(Shown("fog"), 0u);
  EXPECT_EQ(Shown("agent_pill"), 0u);
  Change(Active(2));
  EXPECT_NE(Shown("fog"), 0u);
  EXPECT_NE(Shown("agent_pill"), 0u);
  Change(Active(1));
  EXPECT_EQ(Shown("fog"), 0u);
  EXPECT_EQ(Shown("agent_pill"), 0u);
}

// REG:211-217, :328-332: the hold dropped, the mask and the pill go.
TEST_F(UserTabCoverControllerTest, TheMaskGoesWhenTheTableSays) {
  Open();
  Drive(1);
  ASSERT_NE(Shown("fog"), 0u);
  table_.OnStopped(1, kSession);
  host_.RunTasks();
  EXPECT_EQ(Shown("fog"), 0u);
  EXPECT_EQ(Shown("agent_pill"), 0u);
}

// The mask covers that tab's pane only: the other pane of the split takes
// the pointer, and the focused (other) pane keeps the keyboard.
TEST_F(UserTabCoverControllerTest, TheMaskCoversTheDrivenPaneOnly) {
  Open(Split(1));
  Drive(2);
  ASSERT_NE(Shown("fog"), 0u);
  ASSERT_FALSE(port_.shows.back().regions.empty());
  EXPECT_EQ(port_.shows.back().regions.front(),
            (OverlayRect{770, 0, 510, 800}));
  EXPECT_FALSE(port_.shows.back().focus);
  // The user focuses the driven pane: the mask takes the keyboard.
  Change(Split(2));
  EXPECT_TRUE(port_.shows.back().focus);
}

// REG:257-305, WCV:4202-4237: Take control lifts the mask and keeps the
// pill with Hand back and Finish; Hand back masks it again; Finish drops
// the pill and does not block the agent.
TEST_F(UserTabCoverControllerTest, ThePillsThreeButtonsReachTheTable) {
  Open();
  Drive(1);
  PressPill("take_control");
  EXPECT_TRUE(table_.IsReclaimed(1));
  EXPECT_EQ(table_port_.reclaimed, std::vector<int32_t>{1});
  EXPECT_EQ(Shown("fog"), 0u);
  ASSERT_NE(Shown("agent_pill"), 0u);
  EXPECT_NE(LastPill().find("\"user\":true"), std::string::npos);
  EXPECT_NE(LastPill().find("the agent is waiting"), std::string::npos);

  PressPill("hand_back");
  EXPECT_FALSE(table_.IsReclaimed(1));
  EXPECT_NE(Shown("fog"), 0u);
  EXPECT_NE(LastPill().find("\"user\":false"), std::string::npos);

  PressPill("take_control");
  PressPill("finish");
  EXPECT_FALSE(table_.HasHold(1));
  EXPECT_FALSE(table_.IsReclaimed(1));
  EXPECT_EQ(Shown("fog"), 0u);
  EXPECT_EQ(Shown("agent_pill"), 0u);
}

// The Space's theme and the Developer switch "Show operated pages
// exactly as rendered" as layer A (EdgeFogOverlayView.swift:123-141,
// AgentSpaceOverlayView.swift:44-51: the same views read them).
TEST_F(UserTabCoverControllerTest, TheMaskTakesTheSpacesThemeAndTheSwitch) {
  Open();
  Drive(1);
  EXPECT_NE(LastFog().find("\"theme\":\"mint\""), std::string::npos)
      << LastFog();
  EXPECT_NE(LastFog().find("\"transparent\":false"), std::string::npos);
  EXPECT_NE(LastPill().find("\"minimised\":false"), std::string::npos);
  controller_.SetUnstyledOperatingPage(true);
  host_.RunTasks();
  EXPECT_NE(Shown("fog"), 0u);  // Still in the way of the pointer.
  EXPECT_NE(LastFog().find("\"transparent\":true"), std::string::npos)
      << LastFog();
  EXPECT_NE(LastPill().find("\"minimised\":true"), std::string::npos)
      << LastPill();
}

// WCV:4350-4359, :726-736: once the mask of the focused tab is gone the
// keyboard goes back to that tab's page; a mask that never held it (the
// other pane is focused) gives nothing back.
TEST_F(UserTabCoverControllerTest, TheKeyboardGoesBackToThePageAfterTheMask) {
  Open();
  Drive(1);
  host_.focus_log.clear();
  PressPill("take_control");
  ASSERT_EQ(Shown("fog"), 0u);
  EXPECT_EQ(FocusCalls(), std::vector<std::string>{"instance"});

  PressPill("finish");
  Change(Split(1));
  Drive(2);
  ASSERT_NE(Shown("fog"), 0u);
  host_.focus_log.clear();
  table_.OnStopped(2, kSession);
  host_.RunTasks();
  ASSERT_EQ(Shown("fog"), 0u);
  EXPECT_TRUE(FocusCalls().empty());
}

// SpaceSessionController+Actions.swift:341-357, CommandDispatcher.swift:
// 205-210: Back, Forward and Home do nothing while the focused tab wears
// the mask, by every way in.
TEST_F(UserTabCoverControllerTest, BackForwardAndHomeDoNothingUnderTheMask) {
  Open();
  Drive(1);
  commands_.calls.clear();
  tabs_.calls.clear();
  Key(first_, 100, kVkLeft, kAlt);
  Key(first_, 100, kVkRight, kAlt);
  Page(first_, R"({"v":1,"type":"nav_back"})");
  Page(first_, R"({"v":1,"type":"nav_forward"})");
  // Chromium's own chords are taken here and never reach it.
  EXPECT_TRUE(Handled(kVkHome, kAlt));
  EXPECT_TRUE(Handled(kVkBrowserBack, 0));
  EXPECT_TRUE(Handled(kVkBrowserForward, 0));
  EXPECT_TRUE(Handled(kVkBrowserHome, 0));
  for (const std::string& call : commands_.calls) {
    EXPECT_EQ(call.find("back"), std::string::npos) << call;
    EXPECT_EQ(call.find("forward"), std::string::npos) << call;
  }
  for (const std::string& call : tabs_.calls) {
    EXPECT_EQ(call.find("back"), std::string::npos) << call;
    EXPECT_EQ(call.find("forward"), std::string::npos) << call;
  }
}

// Only the focused tab's mask stops them: a driven tab elsewhere, or a
// taken-back one, leaves Back and Chromium's Home as they are.
TEST_F(UserTabCoverControllerTest, BackAndHomeActWhenTheFocusedTabIsFree) {
  Open();
  Drive(2);
  commands_.calls.clear();
  Key(first_, 100, kVkLeft, kAlt);
  EXPECT_EQ(commands_.calls, std::vector<std::string>{"back 100"});
  EXPECT_FALSE(Handled(kVkHome, kAlt));
  Change(Active(2));
  PressPill("take_control");
  commands_.calls.clear();
  Key(first_, 100, kVkLeft, kAlt);
  EXPECT_EQ(commands_.calls, std::vector<std::string>{"back 100"});
  EXPECT_FALSE(Handled(kVkBrowserHome, 0));
}

// The agent lock is for agent Spaces; the user's sidebar,
// address field and tab shortcuts stay theirs under a user tab's mask.
TEST_F(UserTabCoverControllerTest, TheUsersShortcutsStayUnderTheMask) {
  Open();
  Drive(1);
  tabs_.calls.clear();
  Key(first_, 100, 0x09, incognito_space_test::kCtrl);  // Ctrl+Tab.
  EXPECT_FALSE(tabs_.calls.empty());
}

// Mac TabViewModel.swift:37-60, :94, :187-198: a row shows the
// agent badge while its tab wears the mask (AgentAnimationManager, set by
// REG:320-332 from isDriven), shown or not, and only that row.
TEST_F(UserTabCoverControllerTest, TheDrivenTabsRowCarriesTheAgentMark) {
  Open();
  ASSERT_EQ(LastTabRows(first_).size(), 3u);
  EXPECT_TRUE(Badged(first_).empty());
  Drive(2);
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{2});
  // A row without the mark leaves the member out.
  EXPECT_EQ(LastTabRows(first_)[0].find("\"agent\""), std::string::npos);
}

// REG:257-272 (Take control clears the mask), :278-290 (Hand back applies
// it), :296-306 (Finish), :211-217 (the driver stops): the badge follows
// the table's notice.
TEST_F(UserTabCoverControllerTest, TheAgentMarkFollowsTheTable) {
  Open();
  Drive(1);
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{1});
  PressPill("take_control");
  EXPECT_TRUE(Badged(first_).empty());
  PressPill("hand_back");
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{1});
  table_.OnStopped(1, kSession);
  host_.RunTasks();
  EXPECT_TRUE(Badged(first_).empty());
}

// REG's idle sweep (30 s without a new drive report) lifts the
// mask, and with it the badge.
TEST_F(UserTabCoverControllerTest, TheAgentMarkGoesWhenTheIdleMaskLifts) {
  Open();
  Drive(1);
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{1});
  table_port_.Elapse(31000);
  host_.RunTasks();
  EXPECT_TRUE(Badged(first_).empty());
}

// A split's panes each carry their own mark; the page draws one badge for
// the pair (Mac SidebarCellViews.swift:1046-1063, highestPriority).
TEST_F(UserTabCoverControllerTest, ASplitsPaneCarriesItsOwnAgentMark) {
  Open(Split(1));
  Drive(2);
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{2});
}

// Another Phi window showing the same Space shows its own Browser: its rows
// carry no mark for a tab of the first window's Browser.
TEST_F(UserTabCoverControllerTest, AnotherWindowsRowsCarryNoMark) {
  Open();
  TabsSnapshot others = ThreeTabs();
  for (TabItem& item : others.items) {
    item.id += 10;
  }
  tabs_.windows[200] = others;
  const ShellId second = framework_.ChromiumBrowser(200);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  Drive(1);
  ASSERT_EQ(LastTabRows(second).size(), 3u);
  EXPECT_TRUE(Badged(second).empty());
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{1});
}

}  // namespace
}  // namespace phi_client
