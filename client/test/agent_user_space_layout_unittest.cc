// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.tabGroups.* and
// agentSpace.splitView.* called with a spaceId act on that user Space's
// normal window while "Allow agents to operate your Spaces" is on (Mac
// withLayoutWindow, AgentSpaceRouter+Management.swift:918-951; spaceWindow
// :889-911), under the agent drive context (Windows
// phi_control_dispatcher.cc:1042-1050). Closing
// a group closes its tabs, as on Mac (:1081-1093).

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space_open.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kFirst;
using phi_framework::WindowKind;

constexpr char kCap[] = "capability-a";
constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;
constexpr AgentErrorCode kDisabled =
    AgentErrorCode::kUserSpaceOperationsDisabled;
constexpr AgentErrorCode kSpaceNotOpen = AgentErrorCode::kSpaceNotOpen;
constexpr AgentErrorCode kWindowNotOpen = AgentErrorCode::kWindowNotOpen;

// The framework's part the agent tasks use: grants every request.
class GrantingBrowsers : public AgentBrowsers {
 public:
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  uint64_t RequestAgentBrowser(const std::string&) override {
    return next_token++;
  }
  std::vector<ProfileInfo> Profiles() override {
    return {{"Default", "Your Phi", true}};
  }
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

  uint64_t next_token = 7000;
};

// The switch and the drive context: each SetAgentDriveContext lands in the
// tab backend's call list, so a test reads the order of the context and
// the framework calls in one list.
class SwitchTabs : public UserSpaceTabs {
 public:
  explicit SwitchTabs(FakeTabBackend& tabs) : tabs_(tabs) {}
  std::optional<AgentErrorCode> UserSpaceRefusal() override {
    return on ? std::nullopt : std::optional<AgentErrorCode>(kDisabled);
  }
  void SetAgentDriveContext(const std::string& tag) override {
    tabs_.calls.push_back("drive " + tag);
  }
  void OpenTabBypassingRouting(int64_t, const std::string&) override {}
  int32_t ActiveTab(int64_t) override { return -1; }
  bool ActivateTab(int64_t, int32_t) override { return false; }

  bool on = false;

 private:
  FakeTabBackend& tabs_;
};

class AgentUserSpaceLayoutTest : public IncognitoSpaceTest {
 protected:
  AgentUserSpaceLayoutTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetUserSpaceTabs(&switch_);
  }

  // Default-space in Browser 100: tabs 1, 2, 3 (1 active), 1 and 2 in the
  // blue group "g1" "Work", 3 alone.
  void StartGrouped() {
    Start();
    TabsSnapshot& tabs = tabs_.windows[100];
    for (TabItem& tab : tabs.items) {
      tab.group_id = tab.id == 3 ? "" : "g1";
    }
    TabGroup group;
    group.id = "g1";
    group.title = "Work";
    group.color = phi_framework::TabGroupColor::kBlue;
    tabs.groups = {group};
  }

  // Tabs 2 and 3 of Browser 100 are the split "s1".
  void SplitTwoAndThree() {
    TabsSnapshot& tabs = tabs_.windows[100];
    tabs.items[1].split_id = "s1";
    tabs.items[2].split_id = "s1";
    TabSplit split;
    split.id = "s1";
    split.tabs = {2, 3};
    tabs.splits = {split};
  }

  AgentVerbResult Run(const std::string& type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    principal.connection = 4;
    auto answer = std::make_shared<std::optional<AgentVerbResult>>();
    controller_.agent_tasks()->RunAgentVerb(
        principal, type, payload,
        [answer](const AgentVerbResult& result) { *answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer->has_value()) << type << " was not answered";
    return answer->value_or(AgentVerbResult());
  }
  AgentVerbResult Groups(const std::string& verb, const std::string& payload) {
    return Run("agentSpace.tabGroups." + verb, payload);
  }
  AgentVerbResult Splits(const std::string& verb, const std::string& payload) {
    return Run("agentSpace.splitView." + verb, payload);
  }

  // An agent task "t1" whose Browser 300 came with tab 41.
  void AgentTaskRuns() {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    controller_.agent_tasks()->RunAgentVerb(principal, "agentSpace.create",
                                            R"({"taskId":"t1"})",
                                            [](const AgentVerbResult&) {});
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = 41;
    tab.active = true;
    snapshot.items = {tab};
    tabs_.windows[300] = snapshot;
    framework_.Create({.window = 300,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }

  // The calls but the snapshot reads.
  std::vector<std::string> Calls() const {
    std::vector<std::string> calls;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot", 0) != 0) {
        calls.push_back(call);
      }
    }
    return calls;
  }

  static constexpr char kDrive[] = "drive agent-connection-4";
  static constexpr char kEnd[] = "drive ";

  GrantingBrowsers browsers_;
  SwitchTabs switch_{tabs_};
};

// Mac withLayoutWindow :928: with the switch off every verb of the
// two families on a spaceId answers user_space_operations_disabled, after
// the verb's own fields (an unknown colour and a missing field first, as on
// the agent's task) and before any window is looked for; nothing reaches
// the framework, no drive context is set.
TEST_F(AgentUserSpaceLayoutTest, SwitchOffRefusesAfterTheVerbsOwnFields) {
  StartGrouped();
  tabs_.calls.clear();
  struct Case {
    const char* type;
    const char* payload;
    AgentErrorCode code;
    const char* reason;
  };
  const Case cases[] = {
      {"tabGroups.list", R"({"spaceId":"default-space"})", kDisabled, ""},
      {"tabGroups.list", R"({"spaceId":"nope"})", kDisabled, ""},
      {"tabGroups.create", R"({"spaceId":"default-space","tabIds":[1]})",
       kDisabled, ""},
      {"tabGroups.create", R"({"spaceId":"default-space"})", kInvalid, ""},
      {"tabGroups.create",
       R"({"spaceId":"default-space","tabIds":[1],"color":"mauve"})", kInvalid,
       "unknown_color"},
      {"tabGroups.update", R"({"spaceId":"default-space","token":"g1"})",
       kDisabled, ""},
      {"tabGroups.addTabs",
       R"({"spaceId":"default-space","token":"g1","tabIds":[3]})", kDisabled,
       ""},
      {"tabGroups.removeTabs", R"({"spaceId":"default-space","tabIds":[1]})",
       kDisabled, ""},
      {"tabGroups.ungroup", R"({"spaceId":"default-space","token":"g1"})",
       kDisabled, ""},
      {"tabGroups.close", R"({"spaceId":"default-space","token":"g1"})",
       kDisabled, ""},
      {"splitView.list", R"({"spaceId":"default-space"})", kDisabled, ""},
      {"splitView.create", R"({"spaceId":"default-space","tabIds":[1,2]})",
       kDisabled, ""},
      {"splitView.create", R"({"spaceId":"default-space","tabIds":[1]})",
       kInvalid, ""},
      {"splitView.update", R"({"spaceId":"default-space","splitId":"s1"})",
       kDisabled, ""},
      {"splitView.swap", R"({"spaceId":"default-space","splitId":"s1"})",
       kDisabled, ""},
      {"splitView.remove", R"({"spaceId":"default-space","splitId":"s1"})",
       kDisabled, ""},
      {"splitView.remove", R"({"spaceId":"default-space"})", kInvalid, ""},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(std::string(c.type) + " " + c.payload);
    const AgentVerbResult result =
        Run(std::string("agentSpace.") + c.type, c.payload);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(c.code, result.code);
    EXPECT_EQ(c.reason, result.reason);
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac handleTabGroupsList over spaceWindow (:958-976, :889-911): the
// groups of the Space's normal window. A read: no drive context
// (Windows' row has no kVerbMutates, phi_verb_registry.cc:1881).
TEST_F(AgentUserSpaceLayoutTest, ListReadsTheUserSpacesWindowWithoutAContext) {
  StartGrouped();
  switch_.on = true;
  tabs_.calls.clear();
  const AgentVerbResult list = Groups("list", R"({"spaceId":"default-space"})");
  ASSERT_TRUE(list.ok) << list.reason;
  EXPECT_EQ(R"({"groups":[{"collapsed":false,"color":"blue","tabIds":[1,2],)"
            R"("title":"Work","token":"g1"}]})",
            list.fields_json);
  const AgentVerbResult splits =
      Splits("list", R"({"spaceId":"default-space"})");
  ASSERT_TRUE(splits.ok) << splits.reason;
  EXPECT_EQ(R"({"splits":[]})", splits.fields_json);
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac :979-1093 on the user's window: every changing verb acts on Browser
// 100, inside the drive context of the connection, which ends after the
// framework calls. close closes the group with its tabs.
TEST_F(AgentUserSpaceLayoutTest, EachTabGroupChangeRunsInsideTheDriveContext) {
  StartGrouped();
  switch_.on = true;
  tabs_.next_group = 5;
  struct Case {
    const char* verb;
    const char* payload;
    std::vector<std::string> calls;
  };
  const Case cases[] = {
      {"create",
       R"({"spaceId":"default-space","tabIds":[3],"title":"Docs",)"
       R"("color":"red"})",
       {kDrive, "group_of 100 3", "group_rename 100 g5 Docs",
        "group_color 100 g5 red", kEnd}},
      {"update",
       R"({"spaceId":"default-space","token":"g1","title":"Mail",)"
       R"("collapsed":true})",
       {kDrive, "group_rename 100 g1 Mail", "group_collapse 100 g1 1", kEnd}},
      {"addTabs",
       R"({"spaceId":"default-space","token":"g1","tabIds":[3]})",
       {kDrive, "group_add 100 g1 3", kEnd}},
      {"removeTabs",
       R"({"spaceId":"default-space","tabIds":[1,2]})",
       {kDrive, "group_remove 100 1", "group_remove 100 2", kEnd}},
      {"ungroup",
       R"({"spaceId":"default-space","token":"g1"})",
       {kDrive, "group_ungroup 100 g1", kEnd}},
      {"close",
       R"({"spaceId":"default-space","token":"g1"})",
       {kDrive, "group_close 100 g1", kEnd}},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.verb);
    tabs_.calls.clear();
    const AgentVerbResult result = Groups(c.verb, c.payload);
    EXPECT_TRUE(result.ok) << result.reason;
    EXPECT_EQ(c.calls, Calls());
  }
}

// Mac :1119-1209 on the user's window, two panes: each
// changing verb inside the drive context. The create puts back the tab
// the user had selected after the context has ended, so the user's own
// tab is not reported as driven (as the client puts the selection back outside
// it, agent_user_space_open.cc OpenTabIn).
TEST_F(AgentUserSpaceLayoutTest, EachSplitChangeRunsInsideTheDriveContext) {
  Start();
  switch_.on = true;
  tabs_.calls.clear();
  const AgentVerbResult made =
      Splits("create", R"({"spaceId":"default-space","tabIds":[2,3]})");
  ASSERT_TRUE(made.ok) << made.reason;
  EXPECT_EQ(R"({"splitId":"s1"})", made.fields_json);
  std::vector<std::string> calls = Calls();
  ASSERT_GE(calls.size(), 3u);
  EXPECT_EQ(kDrive, calls.front());
  EXPECT_EQ(1, tabs_.CountCalls("split 100 2 3"));
  const auto end = std::find(calls.begin(), calls.end(), kEnd);
  const auto split = std::find(calls.begin(), calls.end(), "split 100 2 3");
  ASSERT_NE(calls.end(), end);
  EXPECT_LT(split - calls.begin(), end - calls.begin());
  // After the context only the selection of tab 1 again.
  for (auto it = end + 1; it != calls.end(); ++it) {
    EXPECT_EQ(0u, it->rfind("activate", 0)) << *it;
  }

  SplitTwoAndThree();
  tabs_.calls.clear();
  ASSERT_TRUE(Splits("list", R"({"spaceId":"default-space"})").ok);
  EXPECT_EQ(std::vector<std::string>{}, Calls());
  struct Case {
    const char* verb;
    const char* payload;
    std::vector<std::string> calls;
  };
  const Case cases[] = {
      {"swap",
       R"({"spaceId":"default-space","splitId":"s1"})",
       {kDrive, "reverse 100 s1", kEnd}},
      {"update",
       R"({"spaceId":"default-space","splitId":"s1","layout":"horizontal"})",
       {kDrive, "layout 100 s1 horizontal", kEnd}},
      {"remove",
       R"({"spaceId":"default-space","splitId":"s1"})",
       {kDrive, "unsplit 100 s1", kEnd}},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.verb);
    tabs_.calls.clear();
    const AgentVerbResult result = Splits(c.verb, c.payload);
    EXPECT_TRUE(result.ok) << result.reason;
    EXPECT_EQ(c.calls, Calls());
  }
  // Wider splits are refused on the user's window too.
  tabs_.calls.clear();
  const AgentVerbResult wide =
      Splits("create", R"({"spaceId":"default-space","tabIds":[1,2,3]})");
  EXPECT_FALSE(wide.ok);
  EXPECT_EQ("wider_split_not_supported", wide.reason);
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac spaceWindow (:889-911) and withLayoutWindow (:944-946): no normal
// window of the Space answers space_not_open, or window_not_open when a
// windowId was given; windowId narrows to that Browser of the Space. An
// agent Space is refused by spaceWindow (:891) and an Incognito Space's
// Browser is no normal window (:893): the same two answers. Nothing reaches
// the framework, no context is set.
TEST_F(AgentUserSpaceLayoutTest, OnlyANormalWindowOfAUserSpaceIsATarget) {
  StartGrouped();
  AgentTaskRuns();
  NewIncognitoSpace(first_, 100);
  Arrives(101);
  switch_.on = true;
  tabs_.calls.clear();
  struct Case {
    std::string payload;
    AgentErrorCode code;
  };
  const Case cases[] = {
      {R"({"spaceId":"nope"})", kSpaceNotOpen},
      {R"({"spaceId":"s2"})", kSpaceNotOpen},  // A Space with no Browser.
      {R"({"spaceId":"default-space","windowId":999})", kWindowNotOpen},
      {R"({"spaceId":"default-space","windowId":300})", kWindowNotOpen},
      {R"({"spaceId":"default-space","windowId":101})", kWindowNotOpen},
      {R"({"spaceId":"agentspace-1"})", kSpaceNotOpen},
      {R"({"spaceId":"agentspace-1","windowId":300})", kWindowNotOpen},
      {std::string(R"({"spaceId":")") + kFirst + "\"}", kSpaceNotOpen},
      {std::string(R"({"spaceId":")") + kFirst + R"(","windowId":101})",
       kWindowNotOpen},
  };
  for (const Case& c : cases) {
    for (const char* family : {"tabGroups", "splitView"}) {
      SCOPED_TRACE(std::string(family) + " " + c.payload);
      const AgentVerbResult result =
          Run(std::string("agentSpace.") + family + ".list", c.payload);
      EXPECT_FALSE(result.ok);
      EXPECT_EQ(c.code, result.code);
      EXPECT_EQ("", result.reason);
    }
    SCOPED_TRACE(c.payload);
    std::string ungroup = c.payload;
    ungroup.insert(ungroup.size() - 1, R"(,"token":"g1")");
    const AgentVerbResult result = Groups("ungroup", ungroup);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(c.code, result.code);
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
  // The windowId of the Space's own Browser is that window.
  ASSERT_TRUE(Groups("ungroup", R"({"spaceId":"default-space","windowId":100,)"
                                R"("token":"g1"})")
                  .ok);
  EXPECT_EQ((std::vector<std::string>{kDrive, "group_ungroup 100 g1", kEnd}),
            Calls());
}

// The tabs named must be tabs of the user's window, as on the agent's task:
// a tab of the agent's task or of nobody refuses the whole request before any
// context or call.
TEST_F(AgentUserSpaceLayoutTest, ATabOutsideTheUsersWindowRefusesTheRequest) {
  StartGrouped();
  AgentTaskRuns();
  switch_.on = true;
  tabs_.calls.clear();
  for (const char* payload :
       {R"({"spaceId":"default-space","tabIds":[3,41]})",
        R"({"spaceId":"default-space","tabIds":[3,99]})"}) {
    SCOPED_TRACE(payload);
    const AgentVerbResult result = Groups("create", payload);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(kInvalid, result.code);
  }
  const AgentVerbResult split =
      Splits("create", R"({"spaceId":"default-space","tabIds":[3,41]})");
  EXPECT_FALSE(split.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, split.code);
  const AgentVerbResult group =
      Groups("ungroup", R"({"spaceId":"default-space","token":"g9"})");
  EXPECT_FALSE(group.ok);
  EXPECT_EQ("unknown_group", group.reason);
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// A tab the user took back refuses the framework's change under the drive
// context (phi_framework_api.h:1773-1795): the call returns false. The
// agent is told, as Windows tells it (PhiVerbOk(false): invalid_payload,
// phi_verb_registry.cc:322-326); a create that made nothing is
// create_failed as on the agent's task. The context still ends.
TEST_F(AgentUserSpaceLayoutTest,
       ARefusedChangeAnswersAnErrorAndEndsTheContext) {
  StartGrouped();
  switch_.on = true;
  tabs_.actions_succeed = false;
  struct Case {
    const char* type;
    const char* payload;
    AgentErrorCode code;
  };
  const Case cases[] = {
      {"tabGroups.create", R"({"spaceId":"default-space","tabIds":[3]})",
       AgentErrorCode::kCreateFailed},
      {"tabGroups.update",
       R"({"spaceId":"default-space","token":"g1",)"
       R"("title":"x"})",
       kInvalid},
      {"tabGroups.addTabs",
       R"({"spaceId":"default-space","token":"g1","tabIds":[3]})", kInvalid},
      {"tabGroups.removeTabs", R"({"spaceId":"default-space","tabIds":[1]})",
       kInvalid},
      {"tabGroups.ungroup", R"({"spaceId":"default-space","token":"g1"})",
       kInvalid},
      {"tabGroups.close", R"({"spaceId":"default-space","token":"g1"})",
       kInvalid},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.type);
    tabs_.calls.clear();
    const AgentVerbResult result =
        Run(std::string("agentSpace.") + c.type, c.payload);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(c.code, result.code);
    EXPECT_EQ("", result.reason);
    const std::vector<std::string> calls = Calls();
    ASSERT_GE(calls.size(), 2u);
    EXPECT_EQ(kDrive, calls.front());
    EXPECT_EQ(kEnd, calls.back());
  }
  tabs_.calls.clear();
  const AgentVerbResult made =
      Splits("create", R"({"spaceId":"default-space","tabIds":[1,3]})");
  EXPECT_FALSE(made.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, made.code);
  ASSERT_FALSE(Calls().empty());
  EXPECT_EQ(kDrive, Calls().front());
  EXPECT_EQ(kEnd, Calls().back());
  SplitTwoAndThree();
  tabs_.calls.clear();
  const AgentVerbResult update = Splits(
      "update",
      R"({"spaceId":"default-space","splitId":"s1","layout":"horizontal"})");
  EXPECT_FALSE(update.ok);
  EXPECT_EQ(kInvalid, update.code);
  EXPECT_EQ(
      (std::vector<std::string>{kDrive, "layout 100 s1 horizontal", kEnd}),
      Calls());
  for (const char* verb : {"swap", "remove"}) {
    SCOPED_TRACE(verb);
    tabs_.calls.clear();
    const AgentVerbResult result =
        Splits(verb, R"({"spaceId":"default-space","splitId":"s1"})");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(kInvalid, result.code);
    EXPECT_EQ(
        (std::vector<std::string>{
            kDrive,
            std::string(verb == std::string("swap") ? "reverse" : "unsplit") +
                " 100 s1",
            kEnd}),
        Calls());
  }
}

// Mac withLayoutWindow reads spaceId before taskId (:928-950): with the
// switch on, a payload that names both acts on the user's window. The
// taskId path is unchanged: no drive context with the switch on either,
// and a refused call there still answers ok as before (Mac's bridge
// answers ok, :1088-1092).
TEST_F(AgentUserSpaceLayoutTest, TheTaskPathIsUnchanged) {
  StartGrouped();
  AgentTaskRuns();
  switch_.on = true;
  tabs_.calls.clear();
  ASSERT_TRUE(Groups("ungroup", R"({"spaceId":"default-space","taskId":"t1",)"
                                R"("token":"g1"})")
                  .ok);
  EXPECT_EQ((std::vector<std::string>{kDrive, "group_ungroup 100 g1", kEnd}),
            Calls());
  tabs_.calls.clear();
  ASSERT_TRUE(Groups("create", R"({"taskId":"t1","tabIds":[41]})").ok);
  tabs_.actions_succeed = false;
  EXPECT_TRUE(Groups("removeTabs", R"({"taskId":"t1","tabIds":[41]})").ok);
  TabSplit split;
  split.id = "s9";
  split.tabs = {41};
  tabs_.windows[300].splits = {split};
  EXPECT_TRUE(Splits("swap", R"({"taskId":"t1","splitId":"s9"})").ok);
  ASSERT_TRUE(Splits("list", R"({"taskId":"t1"})").ok);
  for (const std::string& call : Calls()) {
    EXPECT_NE(0u, call.rfind("drive", 0)) << call;
  }
}

}  // namespace
}  // namespace phi_client
