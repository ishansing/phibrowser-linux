// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An agent's agentSpace.bookmarks.* through the shell
// controller: the switch read at the request, the default Space the
// controller's (Mac currentDefaultSpaceId), and every Phi window's bookmark
// area told again after a write, as after a write by hand.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/test/fake_access.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

// The framework's part of the agent tasks: nothing but the preferences
// that hold "Allow agents to operate your Spaces".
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

class AgentBookmarksControllerTest : public testing::Test {
 protected:
  AgentBookmarksControllerTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&tabs_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    controller_.SetSpaces(&source_, &instances_);
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return shell;
  }
  AgentVerbResult Run(const char* verb, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = "capability-a";
    principal.capabilities = kAgentSpaceCapability;
    std::optional<AgentVerbResult> answer;
    controller_.agent_tasks()->RunAgentVerb(
        principal, std::string("agentSpace.bookmarks.") + verb, payload,
        [&answer](const AgentVerbResult& result) { answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer.has_value()) << verb;
    return answer.value_or(AgentVerbResult());
  }
  // The last bookmark state the page of `shell` was sent.
  std::string LastBookmarks(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find("\"bookmarks\"") != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(AgentBookmarksControllerTest, AnAgentsWritesShowInTheBookmarkArea) {
  const ShellId shell = Start();
  ASSERT_NE(0, shell);
  AgentVerbResult result = Run("addFolder", R"({"title":"Agent folder"})");
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, result.code);
  SwitchOnlyBrowsers browsers;
  controller_.SetAgentBrowsers(&browsers);
  result = Run("addFolder", R"({"title":"Agent folder"})");
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, result.code);
  EXPECT_TRUE(source_.bookmarks.calls.empty());

  // Read at the request; the default role is on s2, not the shown Space.
  browsers.preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  source_.default_space = "s2";
  result = Run("addFolder", R"({"title":"Elsewhere"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  ASSERT_EQ(1u, source_.bookmarks.Tree("s2").size());

  source_.default_space = "";
  result =
      Run("add", R"({"url":"http://127.0.0.1:8000/a","title":"Agent page"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  ASSERT_EQ(1u, source_.bookmarks.Tree("default-space").size());
  const std::string guid = source_.bookmarks.Tree("default-space")[0].guid;
  EXPECT_NE(std::string::npos, LastBookmarks(shell).find("Agent page"))
      << LastBookmarks(shell);

  result = Run("update", R"({"guid":")" + guid + R"(","title":"Renamed"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ(R"({"spaceId":"default-space"})", result.fields_json);
  EXPECT_NE(std::string::npos, LastBookmarks(shell).find("Renamed"))
      << LastBookmarks(shell);

  const std::string listed = Run("list", "{}").fields_json;
  EXPECT_NE(std::string::npos, listed.find(R"("spaceId":"default-space")"))
      << listed;

  // A removed bookmark leaves the bookmark area.
  result = Run("remove", R"({"guid":")" + guid + R"("})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_TRUE(source_.bookmarks.Tree("default-space").empty());
  EXPECT_EQ(std::string::npos, LastBookmarks(shell).find("Renamed"))
      << LastBookmarks(shell);
}

}  // namespace
}  // namespace phi_client
