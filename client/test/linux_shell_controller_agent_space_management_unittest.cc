// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// agentSpace.spaces.create, .update and .delete in the shell controller:
// the verbs reach the user's Spaces through the agent tasks'
// UI-thread half, read the switch from the settings, and the Space strip
// follows. The rules themselves: agent_space_management_unittest.cc.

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
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;

// The framework's part of the agent tasks: nothing but the settings.
class SettingsOnlyBrowsers : public AgentBrowsers {
 public:
  explicit SettingsOnlyBrowsers(const GlobalPreferences* preferences)
      : preferences_(preferences) {}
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
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  const GlobalPreferences* Preferences() override { return preferences_; }

 private:
  const GlobalPreferences* preferences_;
};

class AgentSpaceManagementControllerTest : public IncognitoSpaceTest {
 protected:
  AgentSpaceManagementControllerTest() : browsers_(&preferences_) {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
    controller_.SetAgentBrowsers(&browsers_);
  }

  // The verb as the channel runs it on the UI thread; its answer.
  AgentVerbResult Run(const char* type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = "capability-a";
    principal.capabilities = kAgentSpaceCapability;
    std::optional<AgentVerbResult> answer;
    controller_.agent_tasks()->RunAgentVerb(
        principal, type, payload,
        [&answer](const AgentVerbResult& result) { answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer.has_value()) << type;
    return answer.value_or(AgentVerbResult::Fail(AgentErrorCode::kInternal));
  }

  FakePreferences preferences_;
  SettingsOnlyBrowsers browsers_;
};

// The three rows are in the registry, answered on the UI thread.
TEST_F(AgentSpaceManagementControllerTest, TheVerbsAreRegistered) {
  for (const char* type :
       {"agentSpace.spaces.create", "agentSpace.spaces.update",
        "agentSpace.spaces.delete"}) {
    const AgentVerbSpec* spec = FindAgentVerb(type, "{}");
    ASSERT_NE(nullptr, spec) << type;
    EXPECT_EQ(nullptr, spec->handler) << type;
    EXPECT_EQ(static_cast<uint32_t>(kAgentSpaceCapability), spec->required);
  }
}

TEST_F(AgentSpaceManagementControllerTest, TheSwitchIsReadFromTheSettings) {
  Start();
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* type :
       {"agentSpace.spaces.create", "agentSpace.spaces.update",
        "agentSpace.spaces.delete"}) {
    EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled,
              Run(type, R"({"name":"N","spaceId":"s2"})").code)
        << type;
  }
  EXPECT_TRUE(source_.created.empty());
  EXPECT_TRUE(source_.updates.empty());
}

// Mac MM:111, :138-148: stored at the end, the strip shows it, and the
// user's window stays where it was.
TEST_F(AgentSpaceManagementControllerTest, ACreatedSpaceJoinsTheStrip) {
  const ShellId shell = Start();
  const AgentVerbResult result = Run(
      "agentSpace.spaces.create",
      R"({"name":"Trips","themeId":"coral","iconName":"sun","profileId":"Default"})");
  ASSERT_TRUE(result.ok) << result.reason;
  EXPECT_EQ(R"({"iconName":"phi:phi-icon-sun","profileId":"Default",)"
            R"("spaceId":"new-1","themeId":"coral"})",
            result.fields_json);
  ASSERT_EQ(1u, source_.created.size());
  EXPECT_EQ("", source_.created[0].second);  // At the end (MM:138-144).
  EXPECT_EQ("new-1", source_.spaces.back().id);
  const std::string strip = LastSpaces(shell);
  EXPECT_NE(std::string::npos, strip.find("\"Trips\"")) << strip;
  EXPECT_NE(std::string::npos, strip.find("phi:phi-icon-sun")) << strip;
  EXPECT_NE(std::string::npos, strip.find("\"coral\"")) << strip;
  EXPECT_EQ("default-space", CurrentOf(shell));
}

TEST_F(AgentSpaceManagementControllerTest, ActivateTakesTheWindowToIt) {
  const ShellId shell = Start();
  ASSERT_TRUE(
      Run("agentSpace.spaces.create", R"({"name":"Go","activate":true})").ok);
  Arrives(200);
  EXPECT_EQ("new-1", CurrentOf(shell));
}

// Without a profile: the active Space's (MM:125-132).
TEST_F(AgentSpaceManagementControllerTest, TheDefaultProfileIsTheWindows) {
  Start();
  ASSERT_TRUE(Run("agentSpace.spaces.create", R"({"name":"P"})").ok);
  EXPECT_EQ("Default", source_.created[0].first.profile_id);
}

TEST_F(AgentSpaceManagementControllerTest, AnUpdateShowsInTheStrip) {
  const ShellId shell = Start();
  const AgentVerbResult result = Run(
      "agentSpace.spaces.update",
      R"({"spaceId":"s2","name":"Desk","themeId":"amber","iconName":"bell"})");
  ASSERT_TRUE(result.ok) << result.reason;
  EXPECT_EQ(R"({"iconName":"phi:phi-icon-bell","themeId":"amber"})",
            result.fields_json);
  const std::string strip = LastSpaces(shell);
  EXPECT_NE(std::string::npos, strip.find("\"Desk\"")) << strip;
  EXPECT_NE(std::string::npos, strip.find("phi:phi-icon-bell")) << strip;
  EXPECT_NE(std::string::npos, strip.find("\"amber\"")) << strip;
}

TEST_F(AgentSpaceManagementControllerTest, AnUpdateOfAnIncognitoSpaceIsNot) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  const AgentVerbResult result =
      Run("agentSpace.spaces.update", std::string(R"({"spaceId":")") +
                                          incognito_space_test::kFirst +
                                          R"(","name":"X"})");
  EXPECT_EQ("unknown_space", result.reason);
  EXPECT_TRUE(source_.updates.empty());
}

TEST_F(AgentSpaceManagementControllerTest, DeleteLeavesTheSpace) {
  const ShellId shell = Start();
  const AgentVerbResult result =
      Run("agentSpace.spaces.delete", R"({"spaceId":"s2"})");
  EXPECT_EQ(AgentErrorCode::kTestRigOnly, result.code);
  EXPECT_EQ(3u, source_.spaces.size());
  EXPECT_NE(std::string::npos, LastSpaces(shell).find("\"s2\""));
}

}  // namespace
}  // namespace phi_client
