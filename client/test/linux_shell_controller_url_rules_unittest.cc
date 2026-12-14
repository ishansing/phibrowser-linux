// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Space URL rules in the shell controller: the routing table
// is pushed once the store is there, and a silent hit the framework hands
// back (OnRouteURLToSpace, phi_framework_api.h:377-384) switches the source
// Phi window to the rule's Space and opens the URL there with the bypassing
// open (Mac routeAskedURL, SpaceManager.swift:8018-8162).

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
#include "client/profile_list.h"
#include "client/test/fake_access.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int32_t kVkDigit1 = 0x31;
constexpr char kUrl[] = "http://localhost:8123/page?name=hit";

UrlRule Rule(const std::string& space, const std::string& host) {
  UrlRule rule;
  rule.id = "r-" + host;
  rule.space_id = space;
  rule.host = host;
  return rule;
}

class UrlRulesTest : public testing::Test {
 protected:
  UrlRulesTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&tabs_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The store is set (the delegate's OpenDataAccount), the shell opens and
  // the startup Browser 100 arrives in the default Space.
  ShellId Start() {
    controller_.SetSpaces(&source_, &instances_);
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    tabs_.calls.clear();
    commands_.calls.clear();
    return shell_;
  }
  void Key(int64_t window, int32_t vk) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, /*shift=*/false,
                          /*alt=*/false, &handled);
    host_.RunTasks();
  }
  std::vector<std::string> Opens() const {
    std::vector<std::string> opens;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open", 0) == 0 || call.rfind("navigate", 0) == 0) {
        opens.push_back(call);
      }
    }
    return opens;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// Pushed once the store is open (the framework is there
// by then: OpenDataAccount runs after OnFrameworkReady).
TEST_F(UrlRulesTest, TheTableIsPushedWhenTheStoreIsSet) {
  source_.url_rules.rules = {Rule("s2", "localhost"),
                             Rule("gone", "dead.localhost")};
  controller_.SetSpaces(&source_, &instances_);
  ASSERT_EQ(1u, instances_.routing_tables.size());
  const std::string& json = instances_.routing_tables[0];
  EXPECT_NE(std::string::npos, json.find(R"("host":"localhost")")) << json;
  EXPECT_NE(std::string::npos, json.find(R"("spaceId":"s2")")) << json;
  EXPECT_EQ(std::string::npos, json.find("dead.localhost")) << json;
}

// The editor's Save writes through the store and, once it
// landed, pushes the table again at once, so the new rule works without a
// restart (Mac applyRuleEdits refreshes routing after the commit,
// SpaceURLRulesEditor.swift:317-318, KT:2776-2818); a refused write changes
// nothing and pushes nothing.
TEST_F(UrlRulesTest, AnEditorWriteThatLandsPushesTheTableAgain) {
  controller_.SetSpaces(&source_, &instances_);
  ASSERT_EQ(1u, instances_.routing_tables.size());
  UrlRuleEdit edit;
  edit.space_id = "s2";
  edit.host = "*.localhost";
  EXPECT_TRUE(controller_.ApplyUrlRuleEditsForSettings({edit}, {}));
  EXPECT_EQ(1, source_.url_rules.writes);
  ASSERT_EQ(2u, instances_.routing_tables.size());
  EXPECT_NE(std::string::npos,
            instances_.routing_tables[1].find(R"("host":"*.localhost")"))
      << instances_.routing_tables[1];
  ASSERT_EQ(1u, controller_.UrlRulesForSettings().size());
  EXPECT_EQ("*.localhost", controller_.UrlRulesForSettings()[0].host);

  source_.url_rules.refuses = true;
  EXPECT_FALSE(controller_.ApplyUrlRuleEditsForSettings({}, {"rule-1"}));
  EXPECT_EQ(2u, instances_.routing_tables.size());
  EXPECT_EQ(1u, controller_.UrlRulesForSettings().size());
}

// Without a store the editor has no rules and nothing can be written.
TEST_F(UrlRulesTest, WithoutAStoreTheEditorHasNoRules) {
  EXPECT_TRUE(controller_.UrlRulesForSettings().empty());
  EXPECT_FALSE(controller_.ApplyUrlRuleEditsForSettings({UrlRuleEdit()}, {}));
  source_.url_rules.rules = {Rule("s2", "localhost")};
  source_.url_rules.usable = false;
  controller_.SetSpaces(&source_, &instances_);
  EXPECT_TRUE(controller_.UrlRulesForSettings().empty());
}

// A store that did not open still pushes: an empty table (Mac pushes one at
// unbind, SpaceManager.swift:7913-7914).
TEST_F(UrlRulesTest, AStoreThatIsNotOpenPushesAnEmptyTable) {
  source_.url_rules.rules = {Rule("s2", "localhost")};
  source_.url_rules.usable = false;
  controller_.SetSpaces(&source_, &instances_);
  ASSERT_EQ(1u, instances_.routing_tables.size());
  EXPECT_EQ(R"({"rules":[],"spaceWindows":{}})", instances_.routing_tables[0]);
}

// The source window switches to the rule's Space and the URL opens
// there as a new foreground tab, by the bypassing open, never NewTab (Mac
// :8119-8144).
TEST_F(UrlRulesTest, AHitSwitchesTheSourceWindowAndOpensTheUrlThere) {
  Start();
  Key(100, kVkDigit1 + 1);  // s2 gets its Browser 200...
  framework_.RequestedBrowser(200, 1);
  Key(200, kVkDigit1);  // ...and the window goes back to the default Space.
  tabs_.calls.clear();
  source_.saved.clear();
  controller_.RouteUrlToSpace("s2", kUrl, 100);
  EXPECT_TRUE(Opens().empty()) << "not inside the framework's callback";
  EXPECT_TRUE(source_.saved.empty());
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"s2"}, source_.saved);
  ASSERT_FALSE(host_.presents.empty());
  EXPECT_EQ(200, host_.presents.back().window);
  EXPECT_EQ(std::vector<std::string>{std::string("open_bypass 200 ") + kUrl},
            Opens());
  EXPECT_TRUE(commands_.calls.empty()) << "never the routed NewTab";
}

// A Space with no Browser yet: the switch asks for one and the URL
// waits on that request, then opens from a task (Linux OpenProfilePage's
// pending request; Windows phi_url_router.cc:326-350; Mac retries until the
// window registers, :8145-8160).
TEST_F(UrlRulesTest, AColdSpaceOpensTheUrlOnceItsBrowserIsThere) {
  Start();
  controller_.RouteUrlToSpace("s2", kUrl, 100);
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"Default"}, instances_.requested_profiles);
  EXPECT_EQ(std::vector<std::string>{"s2"}, source_.saved);
  EXPECT_TRUE(Opens().empty()) << "no Browser of s2 yet";
  framework_.RequestedBrowser(200, 1);
  EXPECT_TRUE(Opens().empty()) << "not inside the Browser's creation";
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{std::string("open_bypass 200 ") + kUrl},
            Opens());
  EXPECT_TRUE(commands_.calls.empty()) << "never the routed NewTab";
}

// A second hit while the Browser is still coming waits on the same request.
TEST_F(UrlRulesTest, TwoHitsForAColdSpaceShareOneRequest) {
  Start();
  controller_.RouteUrlToSpace("s2", kUrl, 100);
  host_.RunTasks();
  controller_.RouteUrlToSpace("s2", std::string(kUrl) + "2", 100);
  host_.RunTasks();
  EXPECT_EQ(1u, instances_.requested_profiles.size());
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  EXPECT_EQ(
      (std::vector<std::string>{std::string("open_bypass 200 ") + kUrl,
                                std::string("open_bypass 200 ") + kUrl + "2"}),
      Opens());
}

// The rule's Space is the one the source window shows: no switch,
// a new tab in the source Browser (Mac :8101-8110; the framework itself lets
// such a navigation through, phi_url_router.cc:281-285, so this is the hit
// that raced a switch).
TEST_F(UrlRulesTest, AHitForTheSpaceShownOpensInPlaceWithoutASwitch) {
  Start();
  controller_.RouteUrlToSpace("default-space", kUrl, 100);
  host_.RunTasks();
  EXPECT_TRUE(source_.saved.empty()) << "no switch";
  EXPECT_TRUE(instances_.requested_profiles.empty());
  EXPECT_EQ(std::vector<std::string>{std::string("open_bypass 100 ") + kUrl},
            Opens());
}

// An agent's rule write goes through the same store and push as
// the editor's Save (Mac applyRuleEdits, MM:745-750), with the switch
// "Allow agents to operate your Spaces" read at the request: off, or no
// preferences, refuses and writes nothing.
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

TEST_F(UrlRulesTest, AnAgentsRuleWriteLandsAndPushesTheTableAgain) {
  Start();
  ASSERT_EQ(1u, instances_.routing_tables.size());
  AgentPrincipal principal;
  principal.protocol = 2;
  principal.capability_id = "capability-a";
  principal.capabilities = kAgentSpaceCapability;
  const auto run = [&](const char* type, const std::string& payload) {
    std::optional<AgentVerbResult> answer;
    controller_.agent_tasks()->RunAgentVerb(
        principal, type, payload,
        [&answer](const AgentVerbResult& result) { answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer.has_value()) << type;
    return answer.value_or(AgentVerbResult());
  };
  const char kAdd[] = "agentSpace.urlRules.add";
  const std::string rule = R"({"spaceId":"s2","host":"*.localhost"})";

  AgentVerbResult result = run(kAdd, rule);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, result.code);
  SwitchOnlyBrowsers browsers;
  FakePreferences& preferences = browsers.preferences;
  controller_.SetAgentBrowsers(&browsers);
  result = run(kAdd, rule);
  EXPECT_EQ(AgentErrorCode::kUserSpaceOperationsDisabled, result.code);
  EXPECT_EQ(0, source_.url_rules.writes);

  preferences.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  result = run(kAdd, rule);
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ(1, source_.url_rules.writes);
  ASSERT_EQ(2u, instances_.routing_tables.size());
  EXPECT_NE(std::string::npos,
            instances_.routing_tables[1].find(R"("host":"*.localhost")"))
      << instances_.routing_tables[1];
  // The Spaces the store holds are the targets.
  result = run(kAdd, R"({"spaceId":"gone","host":"x.localhost"})");
  EXPECT_EQ("unknown_space", result.reason);
  const std::string listed = run("agentSpace.urlRules.list", "{}").fields_json;
  EXPECT_NE(std::string::npos, listed.find(R"("spaceId":"s2")")) << listed;

  // A refused write pushes nothing.
  source_.url_rules.refuses = true;
  result = run("agentSpace.urlRules.delete", R"({"id":"rule-1"})");
  EXPECT_EQ("write_failed", result.reason);
  EXPECT_EQ(2u, instances_.routing_tables.size());
}

}  // namespace
}  // namespace phi_client
