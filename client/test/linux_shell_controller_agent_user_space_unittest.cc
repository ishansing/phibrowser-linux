// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent's reads of the user's Spaces through the shell controller:
// the verbs reach the controller's
// windows through the agent tasks (AgentTaskHost), the switch is the one the
// Developer page sets, and what they read is the controller's own: its
// Spaces, its Phi windows' Browsers and their tabs.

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
#include "client/profile_list.h"
#include "client/test/fake_access.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kCtrl;
using incognito_space_test::kVk1;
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

class AgentUserSpaceReadsTest : public IncognitoSpaceTest {
 protected:
  AgentUserSpaceReadsTest() { controller_.SetAgentBrowsers(&browsers_); }

  void SwitchOn() {
    browsers_.preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  }
  // The verb as the channel runs it on the UI thread; its reply.
  AgentVerbResult Run(const char* type, const std::string& payload = "{}") {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = "capability-a";
    principal.capabilities = kAgentSpaceCapability;
    AgentVerbResult answer;
    bool came = false;
    controller_.agent_tasks()->RunAgentVerb(
        principal, type, payload, [&](const AgentVerbResult& result) {
          EXPECT_FALSE(came) << "replied twice";
          came = true;
          answer = result;
        });
    EXPECT_TRUE(came) << type;
    return answer;
  }
  static bool Has(const AgentVerbResult& result, const std::string& text) {
    return result.fields_json.find(text) != std::string::npos;
  }

  SwitchOnlyBrowsers browsers_;
};

// Off by default, so the agent is refused.
TEST_F(AgentUserSpaceReadsTest, TheSwitchOffRefusesTheReads) {
  Start();
  for (const char* verb : {"agentSpace.spaces.list", "agentSpace.spaces.focus",
                           "agentSpace.spaces.listTabs"}) {
    const AgentVerbResult result = Run(verb, R"({"spaceId":"default-space"})");
    EXPECT_FALSE(result.ok) << verb;
    EXPECT_EQ(result.code, AgentErrorCode::kUserSpaceOperationsDisabled)
        << verb;
  }
}

// The stored Spaces with the window that shows one; the one in
// front is the active one, the default one is marked.
TEST_F(AgentUserSpaceReadsTest, TheListHasTheStoredSpacesAndTheirWindows) {
  Start();
  SwitchOn();
  const AgentVerbResult result = Run("agentSpace.spaces.list");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(Has(result, R"("isActive":true,"isDefault":true,)"
                          R"("name":"Name default-space")"))
      << result.fields_json;
  EXPECT_TRUE(Has(result, R"("spaceId":"default-space","themeId":"mint",)"
                          R"("windowIds":[100]})"))
      << result.fields_json;
  EXPECT_TRUE(Has(result, R"("spaceId":"s2","themeId":"mint",)"
                          R"("windowIds":[]})"))
      << result.fields_json;
  EXPECT_TRUE(Has(result, R"("sortOrder":2,"spaceId":"s3")"))
      << result.fields_json;
}

// The Space in front, its Browser and the active tab.
TEST_F(AgentUserSpaceReadsTest, FocusNamesTheSpaceInFrontAndItsActiveTab) {
  Start();
  SwitchOn();
  const AgentVerbResult result = Run("agentSpace.spaces.focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":false,)"
            R"("spaceId":"default-space","spaceName":"Name default-space",)"
            R"("tab":{"tabId":1,"title":"T1","url":"https://t1/"},)"
            R"("windowId":100})");
}

// Mac :67, :471-482: an Incognito Space in front is flagged with
// no tab, and the list leaves it out.
TEST_F(AgentUserSpaceReadsTest, AnIncognitoSpaceInFrontIsFlaggedWithNoTab) {
  Start();
  SwitchOn();
  NewIncognitoSpace(first_, 100);
  Arrives(101);
  AgentVerbResult result = Run("agentSpace.spaces.focus");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.fields_json,
            R"({"isAgentSpace":false,"isIncognito":true,)"
            R"("spaceId":"space.incognito.1","spaceName":"Incognito"})");
  result = Run("agentSpace.spaces.list");
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(Has(result, "incognito")) << result.fields_json;
  EXPECT_FALSE(Has(result, "101")) << result.fields_json;
  result =
      Run("agentSpace.spaces.listTabs", R"({"spaceId":"space.incognito.1"})");
  EXPECT_EQ(result.code, AgentErrorCode::kSpaceNotOpen);
  result = Run("agentSpace.spaces.listTabs", R"({"windowId":101})");
  EXPECT_EQ(result.code, AgentErrorCode::kWindowNotOpen);
}

// Mac's active Space is the key slot's (SpaceManager.swift:1159-1161), and
// a standalone incognito window is no slot (PhiChromiumCoordinator.swift:
// 2847-2851): with one in front the Space is still the normal window's.
TEST_F(AgentUserSpaceReadsTest, AStandaloneIncognitoWindowIsNoSpace) {
  Start();
  SwitchOn();
  const ShellId incognito = framework_.IncognitoBrowser(250);
  host_.RunTasks();
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  const AgentVerbResult result = Run("agentSpace.spaces.focus");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(Has(result, R"("spaceId":"default-space")"))
      << result.fields_json;
  EXPECT_TRUE(Has(result, R"("windowId":100)")) << result.fields_json;
}

// A Space's tabs from its Browser, also one the window does not
// present now; a Space with no Browser is space_not_open.
TEST_F(AgentUserSpaceReadsTest, ListTabsReadsEachSpacesOwnBrowser) {
  Start();
  SwitchOn();
  AgentVerbResult result =
      Run("agentSpace.spaces.listTabs", R"({"spaceId":"s2"})");
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.code, AgentErrorCode::kSpaceNotOpen);
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2: its first visit asks for one.
  Arrives(400);
  tabs_.windows[400].items[1].active = true;
  tabs_.windows[400].items[0].active = false;
  result = Run("agentSpace.spaces.listTabs", R"({"spaceId":"s2"})");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(Has(result, R"("spaceId":"s2")")) << result.fields_json;
  EXPECT_TRUE(Has(result, R"("windowId":400)")) << result.fields_json;
  EXPECT_TRUE(Has(result, R"({"active":true,"kind":"normal","tabId":2,)"))
      << result.fields_json;
  // The default Space's Browser is hidden now and still read.
  result = Run("agentSpace.spaces.listTabs", R"({"spaceId":"default-space"})");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(Has(result, R"("windowId":100)")) << result.fields_json;
  EXPECT_TRUE(Has(result, R"({"active":true,"kind":"normal","tabId":1,)"))
      << result.fields_json;
  result = Run("agentSpace.spaces.list");
  EXPECT_TRUE(Has(result, R"("isActive":true,"isDefault":false,)"))
      << result.fields_json;
}

// A window that shows the Space in a second Phi window: both are listed,
// the window used last first, and that one is read.
TEST_F(AgentUserSpaceReadsTest, TheWindowUsedLastComesFirst) {
  Start();
  SwitchOn();
  const ShellId second = framework_.ChromiumBrowser(500);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  controller_.OnOverlayReady(second);
  host_.RunTasks();
  controller_.OnShellActivated(second);
  host_.RunTasks();
  const AgentVerbResult result = Run("agentSpace.spaces.list");
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(Has(result, R"("spaceId":"default-space","themeId":"mint",)"
                          R"("windowIds":[500,100]})"))
      << result.fields_json;
}

}  // namespace
}  // namespace phi_client
