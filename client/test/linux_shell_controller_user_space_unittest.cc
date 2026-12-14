// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Phi windows' side of
// agentSpace.spaces.openTab and agentSpace.spaces.activate
// (agent_user_space_open.h UserSpaceWindows), as the shell controller does
// it. Mac SpaceManager.swift:6026-6156, AgentSpaceRouter+Management.swift:
// 889-903.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space_open.h"
#include "client/agent_verbs.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using SpaceKind = UserSpaceWindows::SpaceKind;

struct Opened {
  int count = 0;
  int64_t browser = -1;
  bool fresh = false;
};

class UserSpaceWindowsTest : public testing::Test {
 protected:
  UserSpaceWindowsTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2"),
                      Space("s3", "Profile 1")};
    controller_.SetSpaces(&source_, &instances_);
  }

  void TearDown() override { host_.RunTasks(); }

  // The shell opens and shows the default Space's Browser 100.
  ShellId Start() {
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100, "Default");
    host_.RunTasks();
    return shell_;
  }

  void Open(const std::string& space, bool activate) {
    UserSpaceWindows& windows = controller_;
    windows.OpenUserSpaceBrowser(space, activate,
                                 [this](int64_t browser, bool fresh) {
                                   ++opened_.count;
                                   opened_.browser = browser;
                                   opened_.fresh = fresh;
                                 });
  }

  UserSpaceWindows& windows() { return controller_; }

  // The Archived Tabs restore's request; each answer
  // is appended to `answers_`.
  void Restore(const std::string& space) {
    controller_.ActivateUserSpaceBrowser(
        space, [this](int64_t browser) { answers_.push_back(browser); });
  }

  // A second normal Phi window on the default Space (Browser `browser`),
  // now the one used last.
  ShellId OpenSecondWindow(int64_t browser) {
    const ShellId second = framework_.ChromiumBrowser(browser);
    host_.RunTasks();
    controller_.OnShellPageReady(second);
    controller_.OnOverlayReady(second);
    host_.RunTasks();
    controller_.OnShellActivated(second);
    host_.RunTasks();
    return second;
  }

  // The last quit left one Phi window on default-space (Browser 7) with
  // s2's window parked behind it (8). The start rebuilds 7 as Browser 100;
  // s2 stays parked.
  void StartWithS2Parked() {
    session_restore::RestoreEntry entry;
    entry.window_map = {{7, "default-space"}, {8, "s2"}};
    entry.active_space = "default-space";
    entry.landing = true;
    source_.record = {entry};
    controller_.SetProfiles({{"Default", "Person 1", true}});
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnColdStartParkedWindows(
        R"([{"profile":"Default","windowIds":[8]}])");
    framework_.SessionRestoredBrowser(100, 7);
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
  Opened opened_;
  std::vector<int64_t> answers_;
};

TEST_F(UserSpaceWindowsTest, KnowsTheKindOfASpace) {
  Start();
  EXPECT_EQ(SpaceKind::kUser, windows().KindOfSpace("s2"));
  EXPECT_EQ(SpaceKind::kUnknown, windows().KindOfSpace("nowhere"));
  EXPECT_EQ(SpaceKind::kIncognito, windows().KindOfSpace("space.incognito.1"));
}

// Mac spaceWindow (:889-903): the Space's Browser; a windowId names one.
TEST_F(UserSpaceWindowsTest, FindsTheBrowserOfAUserSpace) {
  Start();
  EXPECT_EQ(100, windows().UserSpaceBrowser("default-space", std::nullopt));
  EXPECT_EQ(100, windows().UserSpaceBrowser("default-space", 100));
  EXPECT_EQ(0, windows().UserSpaceBrowser("default-space", 999));
  EXPECT_EQ(0, windows().UserSpaceBrowser("s2", std::nullopt));
  EXPECT_EQ(0, windows().UserSpaceBrowser("s2", 100));
  EXPECT_TRUE(windows().HasUserWindow());
}

// Mac openWindow with activate (SpaceManager.swift:6135-6141): the window
// used last switches to the Space, which asks for its Browser; answered with
// it, made fresh, from a later task than its creation.
TEST_F(UserSpaceWindowsTest, AnActivatingOpenSwitchesTheWindowToTheSpace) {
  Start();
  const size_t shows = host_.shows.size();
  Open("s2", /*activate=*/true);
  ASSERT_EQ(1u, instances_.requested_profiles.size());
  EXPECT_EQ(0, opened_.count);
  framework_.RequestedBrowser(200, 1);
  EXPECT_EQ(0, opened_.count);  // Not inside the creation.
  host_.RunTasks();
  EXPECT_EQ(1, opened_.count);
  EXPECT_EQ(200, opened_.browser);
  EXPECT_TRUE(opened_.fresh);
  ASSERT_FALSE(host_.presents.empty());
  EXPECT_EQ(200, host_.presents.back().window);
  EXPECT_EQ(shows, host_.shows.size());  // No new window.
  EXPECT_EQ(200, windows().UserSpaceBrowser("s2", std::nullopt));
}

// Mac spawnHiddenWindow (:6143-6155): without activate the Browser comes
// unshown beside the Space the window shows, which stays.
TEST_F(UserSpaceWindowsTest, AQuietOpenLeavesTheWindowOnItsSpace) {
  Start();
  const size_t presents = host_.presents.size();
  Open("s2", /*activate=*/false);
  ASSERT_EQ(1u, instances_.requested_profiles.size());
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  EXPECT_EQ(1, opened_.count);
  EXPECT_EQ(200, opened_.browser);
  EXPECT_TRUE(opened_.fresh);
  EXPECT_EQ(presents, host_.presents.size());
  EXPECT_EQ(100, windows().UserSpaceBrowser("default-space", std::nullopt));
  EXPECT_EQ(200, windows().UserSpaceBrowser("s2", std::nullopt));
}

// The profile cannot be had: no Browser comes, and the answer says so.
TEST_F(UserSpaceWindowsTest, ARefusedRequestAnswersNone) {
  Start();
  instances_.next_token_fails = true;
  for (const bool activate : {true, false}) {
    opened_ = {};
    Open("s2", activate);
    host_.RunTasks();
    EXPECT_EQ(1, opened_.count) << activate;
    EXPECT_EQ(0, opened_.browser) << activate;
  }
}

// The window closed before the Browser came: answered with none.
TEST_F(UserSpaceWindowsTest, AWindowClosedMeanwhileAnswersNone) {
  const ShellId shell = Start();
  Open("s2", /*activate=*/false);
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  EXPECT_EQ(1, opened_.count);
  EXPECT_EQ(0, opened_.browser);
}

// The Space is deleted before its Browser came: its request is void, and
// the answer says none (reply once).
TEST_F(UserSpaceWindowsTest, ASpaceDeletedMeanwhileAnswersNone) {
  Start();
  for (const bool activate : {false, true}) {
    opened_ = {};
    Open(activate ? "s3" : "s2", activate);
    controller_.DeleteSpaceForSettings(activate ? "s3" : "s2");
    host_.RunTasks();
    EXPECT_EQ(1, opened_.count) << activate;
    EXPECT_EQ(0, opened_.browser) << activate;
  }
}

// Mac minted slot (:6117-6119, :6151-6153): with no normal Phi window a new
// one opens for the Space; shown with the keyboard only when activating.
TEST_F(UserSpaceWindowsTest, WithNoWindowANewOneOpens) {
  for (const bool activate : {false, true}) {
    FakeShellHost host;
    FakeSpaceSource source;
    source.spaces = {Space("default-space"), Space("s2")};
    FakeInstanceHost instances;
    LinuxShellController controller(&host, &NoResource, 10, 5);
    controller.SetSpaces(&source, &instances);
    controller.OnProfileLoaded();
    const ShellId first = host.shows.empty() ? 0 : host.shows[0];
    FrameworkDriver framework{&controller, &host};
    framework.ChromiumBrowser(100, "Default");
    host.RunTasks();
    // Its window goes (the Browser first, then the shell).
    host.KillWindow(100);
    controller.OnBrowserWindowClosing(100);
    host.Destroy(first);
    controller.OnShellClosed(first);
    host.RunTasks();
    UserSpaceWindows& windows = controller;
    EXPECT_FALSE(windows.HasUserWindow());
    const size_t shows = host.shows.size();
    Opened opened;
    windows.OpenUserSpaceBrowser("s2", activate,
                                 [&opened](int64_t browser, bool fresh) {
                                   ++opened.count;
                                   opened.browser = browser;
                                   opened.fresh = fresh;
                                 });
    ASSERT_EQ(shows + 1, host.shows.size()) << activate;
    EXPECT_EQ(activate, host.last_activate);
    const uint64_t token = instances.next_token - 1;
    framework.RequestedBrowser(300, token);
    host.RunTasks();
    EXPECT_EQ(1, opened.count) << activate;
    EXPECT_EQ(300, opened.browser) << activate;
    EXPECT_TRUE(opened.fresh) << activate;
    EXPECT_EQ(300, windows.UserSpaceBrowser("s2", std::nullopt)) << activate;
  }
}

// Mac activateInFocusedWindow (:6026-6046): the window used last switches.
TEST_F(UserSpaceWindowsTest, ActivatingSwitchesTheWindowUsedLast) {
  Start();
  windows().ActivateUserSpace("s2");
  ASSERT_EQ(1u, instances_.requested_profiles.size());
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  ASSERT_FALSE(host_.presents.empty());
  EXPECT_EQ(200, host_.presents.back().window);
}

// --- ActivateUserSpaceBrowser (Mac SpaceManager
// .openWindow(forSpaceId:activate: true), SpaceManager.swift:6151-6187) ---

// The Space is shown in the focused window already (Mac SM:6155-6161): its
// Browser, no request, no switch; and the answer does come (an open for a
// Space that has a Browser is never answered, agent_user_space_open.h:44).
TEST_F(UserSpaceWindowsTest, AShownSpaceAnswersWithItsBrowser) {
  Start();
  const size_t presents = host_.presents.size();
  Restore("default-space");
  EXPECT_TRUE(answers_.empty()) << "from a later task";
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{100}, answers_);
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(presents, host_.presents.size());
}

// The Space has a Browser in the focused window, not shown: the window
// switches to it (Mac slot.activate, SM:6158-6160), no request.
TEST_F(UserSpaceWindowsTest, TheFocusedWindowSwitchesToItsHiddenBrowser) {
  Start();
  windows().ActivateUserSpace("s2");
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  ASSERT_EQ(200, host_.presents.back().window);
  Restore("default-space");
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{100}, answers_);
  EXPECT_EQ(1u, instances_.requested_profiles.size());
  EXPECT_EQ(shell_, host_.presents.back().shell);
  EXPECT_EQ(100, host_.presents.back().window);
}

// The Space has a Browser only in another normal Phi window: that window
// switches and is raised with the keyboard (Mac SM:6155-6161, :10743-10752);
// the focused window does not switch; no request.
TEST_F(UserSpaceWindowsTest, TheWindowHoldingTheBrowserSwitchesAndIsRaised) {
  Start();
  windows().ActivateUserSpace("s2");
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  windows().ActivateUserSpace("default-space");
  host_.RunTasks();
  ASSERT_EQ(100, host_.presents.back().window);
  const ShellId second = OpenSecondWindow(500);
  ASSERT_NE(0, second);
  ASSERT_NE(shell_, second);
  const size_t presents = host_.presents.size();
  const size_t shows = host_.shows.size();
  Restore("s2");
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{200}, answers_);
  EXPECT_EQ(1u, instances_.requested_profiles.size());
  ASSERT_LT(presents, host_.presents.size());
  for (size_t i = presents; i < host_.presents.size(); ++i) {
    EXPECT_EQ(shell_, host_.presents[i].shell) << i;
  }
  EXPECT_EQ(200, host_.presents.back().window);
  ASSERT_EQ(shows + 1, host_.shows.size());
  EXPECT_EQ(shell_, host_.shows.back());
  EXPECT_TRUE(host_.last_activate);
}

// Two restores for the same Space while its Browser is asked for: one
// request, both answered with the Browser.
TEST_F(UserSpaceWindowsTest, TwoRestoresShareOneRequest) {
  Start();
  Restore("s2");
  Restore("s2");
  EXPECT_EQ(1u, instances_.requested_profiles.size());
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  EXPECT_EQ((std::vector<int64_t>{200, 200}), answers_);
}

// A parked window of the Space is rebuilt instead of a fresh one (Mac
// SM:6169-6170): answered with the rebuilt Browser.
TEST_F(UserSpaceWindowsTest, AParkedWindowIsRebuiltAndAnswers) {
  StartWithS2Parked();
  Restore("s2");
  host_.RunTasks();  // The rebuild is asked for from a later task.
  ASSERT_EQ(1u, instances_.materialized.size());
  EXPECT_TRUE(instances_.requested_profiles.empty());
  framework_.SessionRestoredBrowser(300, 8);
  EXPECT_TRUE(answers_.empty()) << "not inside the Browser's creation";
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{300}, answers_);
}

// A rebuild that fails answers none (Mac create_failed, SM:6172-6178).
TEST_F(UserSpaceWindowsTest, AFailedRebuildAnswersNone) {
  StartWithS2Parked();
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  Restore("s2");
  host_.RunTasks();
  ASSERT_EQ(1u, instances_.materialized.size());
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{0}, answers_);
}

// The window is switched to a third Space while waiting: the Browser still
// comes for the target Space and is the answer; the window is not switched
// back (Mac TAC:530-574 checks only the Browser's Space and profile).
TEST_F(UserSpaceWindowsTest, ASwitchMeanwhileStillAnswersTheTargetBrowser) {
  Start();
  Restore("s2");
  windows().ActivateUserSpace("s3");
  ASSERT_EQ(2u, instances_.requested_profiles.size()) << "s3 asks its own";
  framework_.RequestedBrowser(200, 1);  // s2's request.
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{200}, answers_);
  for (const FakeShellHost::Present& present : host_.presents) {
    EXPECT_NE(200, present.window);
  }
}

// The Browser goes before the posted answer runs: answered with none.
TEST_F(UserSpaceWindowsTest, ABrowserGoneBeforeTheAnswerAnswersNone) {
  Start();
  windows().ActivateUserSpace("s2");
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  Restore("default-space");
  host_.KillWindow(100);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{0}, answers_);
}

// The verbs reach the controller through the agent tasks' UI thread half,
// and are refused until the framework side is given.
class SwitchedOnTabs : public UserSpaceTabs {
 public:
  std::optional<AgentErrorCode> UserSpaceRefusal() override {
    return std::nullopt;
  }
  void SetAgentDriveContext(const std::string& tag) override {}
  void OpenTabBypassingRouting(int64_t browser,
                               const std::string& url) override {
    opened.push_back(browser);
  }
  int32_t ActiveTab(int64_t browser) override { return -1; }
  bool ActivateTab(int64_t browser, int32_t tab) override { return false; }
  std::vector<int64_t> opened;
};

TEST_F(UserSpaceWindowsTest, TheAgentTasksAnswerTheVerbs) {
  Start();
  AgentPrincipal principal;
  principal.capability_id = "cap";
  principal.connection = 1;
  std::vector<AgentVerbResult> answers;
  const auto reply = [&answers](const AgentVerbResult& result) {
    answers.push_back(result);
  };
  controller_.agent_tasks()->RunAgentVerb(
      principal, "agentSpace.spaces.activate", R"({"spaceId":"s2"})", reply);
  ASSERT_EQ(1u, answers.size());
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, answers[0].code);
  EXPECT_TRUE(instances_.requested_profiles.empty());

  SwitchedOnTabs tabs;
  controller_.SetUserSpaceTabs(&tabs);
  controller_.agent_tasks()->RunAgentVerb(
      principal, "agentSpace.spaces.openTab",
      R"({"spaceId":"default-space","url":"http://127.0.0.1/a"})", reply);
  ASSERT_EQ(2u, answers.size());
  EXPECT_TRUE(answers[1].ok);
  EXPECT_EQ(std::vector<int64_t>{100}, tabs.opened);
  controller_.agent_tasks()->RunAgentVerb(
      principal, "agentSpace.spaces.activate", R"({"spaceId":"s2"})", reply);
  ASSERT_EQ(3u, answers.size());
  EXPECT_TRUE(answers[2].ok);
  EXPECT_EQ(1u, instances_.requested_profiles.size());
  controller_.SetUserSpaceTabs(nullptr);
}

}  // namespace
}  // namespace phi_client
