// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Pinned tabs for agents through the shell controller: the agent's
// pinnedTabs verbs reach the controller's pin store through the agent tasks
// (AgentTaskHost), and what the user sees follows as after their own pin
// edits: every Phi window's pinned area at once, an open pinned tab loads a
// changed address in place (Mac BrowserState.swift:983-991, :1038-1044),
// and the tab of a removed record stays as a normal tab (Mac :1120-1127,
// :1340-1363).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/test/fake_access.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

// The framework's part of the agent tasks: nothing but the preferences.
class SwitchOnlyBrowsers : public AgentBrowsers {
 public:
  uint64_t RequestAgentBrowser(const std::string&) override { return 0; }
  std::vector<ProfileInfo> Profiles() override { return {}; }
  std::vector<std::string> DisallowedProfiles() override { return {}; }
  void CloseBrowser(int64_t) override {}
  int32_t TabOfTarget(const std::string&) override { return -1; }
  std::string JavaScriptDialogState(const std::string&) override { return ""; }
  bool HandleJavaScriptDialog(const std::string&,
                              bool,
                              const std::optional<std::string>&,
                              bool*) override {
    return false;
  }
  void SetAgentMode(int64_t, bool) override {}
  std::string DownloadsJson(int64_t) override { return ""; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  const GlobalPreferences* Preferences() override { return &preferences; }

  FakePreferences preferences;
};

PinRecord Rec(const char* guid, const char* url) {
  PinRecord record;
  record.guid = guid;
  record.url = url;
  record.title = "Saved";
  return record;
}

class AgentPinnedTabsControllerTest : public testing::Test {
 protected:
  AgentPinnedTabsControllerTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetAgentBrowsers(&browsers_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100, whose tab 2
  // is bound to the record A; a second window with Browser 200.
  void Start() {
    source_.pins.records = {Rec("A", "http://127.0.0.1:1/a")};
    tabs_.windows[100] = ThreeTabs();
    tabs_.windows[100].items[1].tag = "A";
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    tabs_.windows[200] = ThreeTabs();
    second_ = framework_.ChromiumBrowser(200);
    controller_.OnShellPageReady(second_);
    host_.RunTasks();
    browsers_.preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
    tabs_.calls.clear();
  }
  AgentVerbResult Run(const char* verb, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = "capability-a";
    principal.capabilities = kAgentSpaceCapability;
    AgentVerbResult answer;
    bool came = false;
    controller_.agent_tasks()->RunAgentVerb(
        principal, std::string("agentSpace.pinnedTabs.") + verb, payload,
        [&](const AgentVerbResult& result) {
          came = true;
          answer = result;
        });
    EXPECT_TRUE(came) << verb;
    host_.RunTasks();
    return answer;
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
  static bool Contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  SwitchOnlyBrowsers browsers_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
  ShellId second_ = 0;
};

// Rule 7 through the controller: off, nothing is read or written.
TEST_F(AgentPinnedTabsControllerTest, TheSwitchOffRefusesTheVerbs) {
  Start();
  browsers_.preferences.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
            Run("add", R"({"url":"http://127.0.0.1:1/n"})").code);
  ASSERT_EQ(1u, source_.pins.records.size());
}

// The list reads the controller's store for the Space in front.
TEST_F(AgentPinnedTabsControllerTest, TheListReadsTheStore) {
  Start();
  const AgentVerbResult result = Run("list", "{}");
  ASSERT_TRUE(result.ok) << result.reason;
  EXPECT_TRUE(Contains(result.fields_json, R"("guid":"A")"))
      << result.fields_json;
  EXPECT_TRUE(Contains(result.fields_json,
                       R"("profileId":"Default","spaceId":"default-space")"))
      << result.fields_json;
}

// An added record is in the pinned area of both Phi windows at once.
TEST_F(AgentPinnedTabsControllerTest, AnAddedRecordShowsInEveryWindow) {
  Start();
  const AgentVerbResult result =
      Run("add", R"({"url":"http://127.0.0.1:1/n","title":"New"})");
  ASSERT_TRUE(result.ok) << result.reason;
  for (ShellId shell : {first_, second_}) {
    EXPECT_TRUE(Contains(LastPage(shell, "\"pinned\""), "http://127.0.0.1:1/n"))
        << shell;
  }
}

// A changed address: the open tab bound to the record loads it in place;
// the areas show it. A title alone loads nothing.
TEST_F(AgentPinnedTabsControllerTest, AChangedAddressLoadsInTheOpenTab) {
  Start();
  ASSERT_TRUE(Run("update", R"({"guid":"A","title":"Only"})").ok);
  EXPECT_EQ(0, tabs_.CountCalls("inplace"));
  ASSERT_TRUE(Run("update", R"({"guid":"A","url":"http://127.0.0.1:1/b"})").ok);
  EXPECT_EQ(1, tabs_.CountCalls("inplace 100 2 http://127.0.0.1:1/b"));
  EXPECT_EQ(1, tabs_.CountCalls("inplace"));
  EXPECT_TRUE(
      Contains(LastPage(second_, "\"pinned\""), "http://127.0.0.1:1/b"));
}

// A removed record leaves every pinned area; its open tab stays as a
// normal tab (its mark is cleared).
TEST_F(AgentPinnedTabsControllerTest, ARemovedRecordsTabBecomesNormal) {
  Start();
  ASSERT_TRUE(Run("remove", R"({"guid":"A"})").ok);
  EXPECT_TRUE(source_.pins.records.empty());
  EXPECT_EQ("", tabs_.windows[100].items[1].tag);
  EXPECT_TRUE(Contains(LastPage(first_, "\"tabs\""), "\"id\":2,"));
  for (ShellId shell : {first_, second_}) {
    EXPECT_TRUE(Contains(LastPage(shell, "\"pinned\""), "\"items\":[]"))
        << shell;
  }
}

}  // namespace
}  // namespace phi_client
