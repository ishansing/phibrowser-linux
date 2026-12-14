// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Agent Autoview through the controller: the "..." row, the
// moments the rule is evaluated and what a switch does. Mac
// AgentSpaceManager.swift:1175-1206 (the rule), MENU :1622-1634 (the
// toggle), Windows phi_app_menu.cc:480-486 (the row's grey and tick).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_autoview.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;
using phi_framework::WindowKind;

constexpr char kCap[] = "capability-a";
constexpr char kAutoviewRow[] = "app_agent_autoview";

class GrantingAgentBrowsers : public AgentBrowsers {
 public:
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  void SetAgentMode(int64_t window, bool enabled) override {
    modes.emplace_back(window, enabled);
  }
  std::vector<std::pair<int64_t, bool>> modes;
  uint64_t RequestAgentBrowser(const std::string&) override {
    return next_token++;
  }
  std::vector<ProfileInfo> Profiles() override {
    return {{"Default", "Your Phi", true}};
  }
  std::vector<std::string> DisallowedProfiles() override { return {}; }
  void CloseBrowser(int64_t window) override { closed.push_back(window); }
  int32_t TabOfTarget(const std::string&) override { return -1; }
  std::string JavaScriptDialogState(const std::string&) override { return ""; }
  bool HandleJavaScriptDialog(const std::string&,
                              bool,
                              const std::optional<std::string>&,
                              bool*) override {
    return false;
  }

  uint64_t next_token = 7000;
  std::vector<int64_t> closed;
};

class FakeAutoviewSettings : public AgentAutoviewSettings {
 public:
  bool On() const override { return on; }
  void SetOn(bool value) override {
    on = value;
    ++writes;
  }
  bool AgentsAllowed() const override { return allowed; }

  bool on = false;
  bool allowed = true;
  int writes = 0;
};

class AutoviewTest : public IncognitoSpaceTest {
 protected:
  AutoviewTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
    controller_.SetAgentAutoview(&settings_);
  }

  AgentTaskHost* tasks() { return controller_.agent_tasks(); }

  bool Run(const char* type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    answers_.push_back(std::make_unique<bool>(false));
    bool* ok = answers_.back().get();
    tasks()->RunAgentVerb(
        principal, type, payload,
        [ok](const AgentVerbResult& result) { *ok = result.ok; });
    host_.RunTasks();
    return *ok;
  }
  // A verb whose posted tasks are not run: what it posts can be looked at.
  void RunHeld(const char* type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    tasks()->RunAgentVerb(principal, type, payload,
                          [](const AgentVerbResult&) {});
  }
  static std::string Task(const char* id, const char* more = "") {
    return std::string("{\"taskId\":\"") + id + "\"" + more + "}";
  }
  // The task `id` is created and its Browser `window` is announced, with the
  // posted tasks (the create's answer, and the rule's wait) not run yet.
  void TaskArrives(const char* id, int64_t window, const char* more = "") {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    tasks()->RunAgentVerb(principal, "agentSpace.create", Task(id, more),
                          [](const AgentVerbResult&) {});
    host_.RunTasks();
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = static_cast<int32_t>(window);
    tab.url = "file:///agent.html";
    tab.title = "agent page";
    tab.active = true;
    snapshot.items.push_back(tab);
    tabs_.windows[window] = snapshot;
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
  }
  // The task runs and the rule's wait is over.
  void TaskRuns(const char* id, int64_t window, const char* more = "") {
    TaskArrives(id, window, more);
    host_.RunTasks();
  }
  ShellId SecondWindow(int64_t window) {
    const ShellId shell = framework_.ChromiumBrowser(window);
    host_.RunTasks();
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  // How many of the tasks posted so far wait kAutoviewSettleMs.
  int Settling() const {
    int count = 0;
    for (const FakeShellHost::Task& task : host_.tasks) {
      count += task.delay_ms == kAutoviewSettleMs;
    }
    return count;
  }
  int InstanceFocuses() const {
    int count = 0;
    for (const std::string& entry : host_.focus_log) {
      count += entry == "instance";
    }
    return count;
  }
  static bool Checked(const std::string& menu) {
    return OverlayMenuRow(menu, kAutoviewRow).find("\"checked\":true") !=
           std::string::npos;
  }

  GrantingAgentBrowsers browsers_;
  FakeAutoviewSettings settings_;
  int64_t now_ms_ = 10'000'000;
  std::vector<std::unique_ptr<bool>> answers_;
};

// --- The row ---------------------------------------------------------------

TEST_F(AutoviewTest, TheRowIsGreyAndUntickedWhileAgentsAreNotAllowed) {
  Start();
  settings_.allowed = false;
  OpenAppMenu(first_);
  const std::string menu = LastMenu(first_);
  EXPECT_EQ(std::optional<bool>(false), RowEnabled(menu, kAutoviewRow));
  EXPECT_FALSE(Checked(menu));
}

TEST_F(AutoviewTest, TheRowIsUsableAndTickedWhileItIsOn) {
  Start();
  OpenAppMenu(first_);
  EXPECT_EQ(std::optional<bool>(true),
            RowEnabled(LastMenu(first_), kAutoviewRow));
  EXPECT_FALSE(Checked(LastMenu(first_)));
  settings_.on = true;
  OpenAppMenu(first_);
  EXPECT_TRUE(Checked(LastMenu(first_)));
}

TEST_F(AutoviewTest, APressTogglesThePreference) {
  Start();
  OpenAppMenu(first_);
  ChooseIn(first_, kAutoviewRow);
  EXPECT_TRUE(settings_.on);
  OpenAppMenu(first_);
  ChooseIn(first_, kAutoviewRow);
  EXPECT_FALSE(settings_.on);
  EXPECT_EQ(2, settings_.writes);
}

TEST_F(AutoviewTest, APressWhileAgentsAreNotAllowedDoesNothing) {
  Start();
  OpenAppMenu(first_);
  settings_.allowed = false;
  ChooseIn(first_, kAutoviewRow);
  EXPECT_FALSE(settings_.on);
  EXPECT_EQ(0, settings_.writes);
}

// --- When the rule runs ----------------------------------------------------

TEST_F(AutoviewTest, OffADoneTaskSwitchesNothing) {
  Start();
  TaskRuns("t1", 300);
  EXPECT_EQ(0, Settling());
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(100, host_.presented_instance(first_));
}

// Mac AgentSpaceManager.swift:788, :941: 0.8 s after the task has its
// window and runs.
TEST_F(AutoviewTest, ATaskThatRunsIsShownAfterTheSettlingWait) {
  Start();
  settings_.on = true;
  TaskArrives("t1", 300);
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(1, Settling());
  host_.RunTasks();
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
  EXPECT_EQ(300, host_.presented_instance(first_));
}

// Autoview never moves the keyboard: the press of a pip focuses the page
// (shell header rule 25), a switch of Autoview does not.
TEST_F(AutoviewTest, ASwitchDoesNotTakeTheKeyboard) {
  Start();
  settings_.on = true;
  const size_t shows = host_.shows.size();
  TaskRuns("t1", 300);
  ASSERT_EQ("agentspace-1", CurrentOf(first_));
  EXPECT_EQ(0, InstanceFocuses());
  EXPECT_EQ(shows, host_.shows.size());
}

// The switch is the press of the pip: what the window showed before is
// remembered, and what was unseen is seen.
TEST_F(AutoviewTest, ASwitchIsThePipsPath) {
  Start();
  Page(first_, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  Arrives(150);
  settings_.on = true;
  TaskRuns("t1", 300);
  ASSERT_EQ("agentspace-1", CurrentOf(first_));
  Run("agentSpace.setState", Task("t1", ",\"state\":\"idle\""));
  Run("agentSpace.complete", Task("t1"));
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ("s2", CurrentOf(first_));
}

TEST_F(AutoviewTest, ASecondRunningTaskDoesNotTakeTheViewFromTheWatchedOne) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  TaskRuns("t2", 301);
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
  EXPECT_EQ(300, host_.presented_instance(first_));
}

// Mac :1368: the idle edge of the watched task lets the other one take over,
// at once.
TEST_F(AutoviewTest, TheWatchedTaskGoingIdleHandsTheViewToTheRunningOne) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  TaskRuns("t2", 301);
  Run("agentSpace.setState", Task("t1", ",\"state\":\"idle\""));
  EXPECT_EQ("agentspace-2", CurrentOf(first_));
  EXPECT_EQ(301, host_.presented_instance(first_));
  // The running edge of the first one does not pull it back: it watches a
  // running task.
  Run("agentSpace.setState", Task("t1", ",\"state\":\"running\""));
  EXPECT_EQ("agentspace-2", CurrentOf(first_));
}

TEST_F(AutoviewTest, ARunningEdgeSurfacesTheTaskAtOnce) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  Run("agentSpace.setState", Task("t1", ",\"state\":\"idle\""));
  EXPECT_EQ("default-space", CurrentOf(first_));
  Run("agentSpace.setState", Task("t1", ",\"state\":\"running\""));
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
}

// A caption alone, the user's own look at a pip and an error are no run-state
// event (Mac evaluates in setRunState only): the user who left a running
// agent's Space is not pulled back by them.
TEST_F(AutoviewTest, ACaptionAndAVisitAreNoEvent) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  ASSERT_EQ("agentspace-1", CurrentOf(first_));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  Run("agentSpace.setState", Task("t1", ",\"caption\":\"thinking\""));
  EXPECT_EQ("default-space", CurrentOf(first_));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_EQ("default-space", CurrentOf(first_));
  // The state itself is the event, even when it only repeats.
  Run("agentSpace.setState", Task("t1", ",\"state\":\"running\""));
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
}

TEST_F(AutoviewTest, TheTaskCompletingHandsTheViewOnAfterTheSettlingWait) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  TaskRuns("t2", 301);
  ASSERT_EQ("agentspace-1", CurrentOf(first_));
  RunHeld("agentSpace.complete", Task("t1"));
  // Waiting: nothing has been handed on yet.
  EXPECT_EQ(1, Settling());
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  host_.RunTasks();
  EXPECT_EQ("agentspace-2", CurrentOf(first_));
  EXPECT_EQ(301, host_.presented_instance(first_));
}

TEST_F(AutoviewTest, TurningItOnSurfacesARunningTaskAtOnce) {
  Start();
  TaskRuns("t1", 300);
  ASSERT_EQ("default-space", CurrentOf(first_));
  OpenAppMenu(first_);
  ChooseIn(first_, kAutoviewRow);
  EXPECT_TRUE(settings_.on);
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
}

TEST_F(AutoviewTest, TurningItOffLeavesTheViewAlone) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  OpenAppMenu(first_);
  ChooseIn(first_, kAutoviewRow);
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
  TaskRuns("t2", 301);
  Run("agentSpace.setState", Task("t1", ",\"state\":\"idle\""));
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
}

TEST_F(AutoviewTest, WithAgentsNotAllowedItSwitchesNothing) {
  Start();
  settings_.on = true;
  settings_.allowed = false;
  TaskRuns("t1", 300);
  EXPECT_EQ("default-space", CurrentOf(first_));
}

// A link the user opens in an agent Space is never grouped
// (Mac windowAllowsGroupingTabsOpenedFromLinks, BrowserState.swift:3877-3884:
// not even while the user has taken the task over: the Space is the same).
TEST_F(AutoviewTest, ALinkOpenedInAnAgentSpaceIsNeverGrouped) {
  Start();
  settings_.on = true;
  TaskRuns("t1", 300);
  ASSERT_EQ("agentspace-1", CurrentOf(first_));
  ASSERT_EQ(300, host_.presented_instance(first_));
  // The opener carries a pinned tab's mark: an agent Space shows no
  // pinned tabs, so it stays an ordinary opener and nothing is moved either.
  PinRecord pin;
  pin.guid = "P";
  pin.url = "file:///pinned.html";
  source_.pins.records = {pin};
  TabsSnapshot two = tabs_.windows[300];
  two.items.front().tag = "P";
  TabItem link;
  link.id = 301;
  link.url = "file:///link.html";
  two.items.push_back(link);
  tabs_.windows[300] = two;
  ViewOf view(300, two);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kBulk);
  controller_.SetGroupTabsOpenedFromLinks(true);
  tabs_.calls.clear();
  controller_.OnUserOpenedLinkTab(300, 301, 300, "");
  // Nothing: neither grouped nor moved.
  EXPECT_TRUE(tabs_.calls.empty());
}

// --- Which window ----------------------------------------------------------

// The task is hosted in the window used last; the one the user is in is not
// touched, and neither it nor the other is activated.
TEST_F(AutoviewTest, OnlyTheHostWindowSwitchesWhicheverHasTheKeyboard) {
  Start();
  const ShellId second = SecondWindow(200);
  settings_.on = true;
  TaskArrives("t1", 300);
  // The user goes to the first window while the task is on its way.
  controller_.OnShellActivated(first_);
  const size_t shows = host_.shows.size();
  host_.RunTasks();
  EXPECT_EQ("agentspace-1", CurrentOf(second));
  EXPECT_EQ(300, host_.presented_instance(second));
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(100, host_.presented_instance(first_));
  EXPECT_EQ(shows, host_.shows.size());
}

}  // namespace
}  // namespace phi_client
