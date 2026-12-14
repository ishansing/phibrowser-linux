// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.tabGroups.* on the agent's own task (Mac
// AgentSpaceRouter+Management.swift:866-1037, the taskId path of
// withLayoutWindow).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::WindowKind;

constexpr char kCapA[] = "capability-a";
constexpr char kCapB[] = "capability-b";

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
  void CloseBrowser(int64_t window) override { closed.push_back(window); }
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
  std::vector<int64_t> closed;
};

class AgentTabGroupsTest : public IncognitoSpaceTest {
 protected:
  AgentTabGroupsTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
  }

  AgentTaskHost* tasks() { return controller_.agent_tasks(); }

  // A verb as the channel runs it on the UI thread, and its answer.
  AgentVerbResult Run(const char* type,
                      const std::string& payload,
                      const char* capability = kCapA) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    auto answer = std::make_shared<std::optional<AgentVerbResult>>();
    tasks()->RunAgentVerb(
        principal, type, payload,
        [answer](const AgentVerbResult& result) { *answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer->has_value()) << type << " was not answered";
    return answer->value_or(AgentVerbResult());
  }
  // A task `id` of `capability` whose Browser `window` came with `tabs`.
  // The create is answered only once its Browser came.
  void TaskRuns(const char* id,
                int64_t window,
                const TabsSnapshot& tabs,
                const char* capability = kCapA) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    tasks()->RunAgentVerb(principal, "agentSpace.create",
                          std::string(R"({"taskId":")") + id + "\"}",
                          [](const AgentVerbResult&) {});
    tabs_.windows[window] = tabs;
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }
  // Tabs 41, 42, 43 (41 active), 41 and 42 in the blue group "g1" "Work".
  static TabsSnapshot Grouped() {
    TabsSnapshot snapshot;
    for (int32_t id : {41, 42, 43}) {
      TabItem tab;
      tab.id = id;
      tab.url = "file:///page" + std::to_string(id) + ".html";
      tab.active = id == 41;
      tab.group_id = id == 43 ? "" : "g1";
      snapshot.items.push_back(tab);
    }
    TabGroup group;
    group.id = "g1";
    group.title = "Work";
    group.color = phi_framework::TabGroupColor::kBlue;
    snapshot.groups = {group};
    return snapshot;
  }
  // The clock moves on; the posted tasks (the 10 s tick among them) run.
  void Pass(int64_t ms) {
    now_ms_ += ms;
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

  GrantingBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
};

// Mac handleTabGroupsList (MR:903-920): each group's token, title, colour,
// collapsed and its member tabs in strip order.
TEST_F(AgentTabGroupsTest, ListAnswersTheTasksGroups) {
  Start();
  TaskRuns("t1", 300, Grouped());
  const AgentVerbResult list =
      Run("agentSpace.tabGroups.list", R"({"taskId":"t1"})");
  ASSERT_TRUE(list.ok);
  EXPECT_EQ(R"({"groups":[{"collapsed":false,"color":"blue","tabIds":[41,42],)"
            R"("title":"Work","token":"g1"}]})",
            list.fields_json);
}

// Mac's guards in Mac's order (MR:866-1037): the verb's own fields
// (invalid), an unknown colour (before the task: MR:928-929, :950-951), the
// user's Space (MR:870-872; Linux has no "operate your Spaces" switch and
// it is off), a taskId (MR:887), the
// caller's own task (unknown_task: MR:888), then the group (MR:954, :978,
// :1010, :1029). Mac's names ride invalid_payload's reason, as
// unknown_target does. Nothing reaches the tabs.
TEST_F(AgentTabGroupsTest, EachVerbChecksItsPayloadThenTheTaskThenTheGroup) {
  Start();
  TaskRuns("t1", 300, Grouped());
  tabs_.calls.clear();
  struct Case {
    const char* verb;
    const char* payload;
    const char* capability;
    AgentErrorCode code;
    const char* reason;
  };
  constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;
  constexpr AgentErrorCode kUnknownTask = AgentErrorCode::kUnknownTask;
  constexpr AgentErrorCode kUserSpace =
      AgentErrorCode::kUserSpaceOperationsDisabled;
  const Case cases[] = {
      {"list", "[]", kCapA, kInvalid, ""},
      {"list", "{}", kCapA, kInvalid, ""},
      {"list", R"({"taskId":1})", kCapA, kInvalid, ""},
      {"list", R"({"taskId":"t1"})", kCapB, kUnknownTask, ""},
      {"list", R"({"taskId":"nope"})", kCapA, kUnknownTask, ""},
      {"create", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,"42"]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,1.5]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":42})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[43],"color":"mauve"})", kCapA,
       kInvalid, "unknown_color"},
      {"create", R"({"taskId":"t1","tabIds":[43],"color":"mauve"})", kCapB,
       kInvalid, "unknown_color"},
      {"create", R"({"tabIds":[43],"color":"Blue","spaceId":"s"})", kCapA,
       kInvalid, "unknown_color"},
      {"create", R"({"taskId":"t1","tabIds":[43]})", kCapB, kUnknownTask, ""},
      {"update", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"update", R"({"taskId":"t1","token":7})", kCapA, kInvalid, ""},
      {"update", R"({"taskId":"t1","token":"g1","color":"mauve"})", kCapA,
       kInvalid, "unknown_color"},
      {"update", R"({"taskId":"t1","token":"g1","title":"x"})", kCapB,
       kUnknownTask, ""},
      {"update", R"({"taskId":"t1","token":"g9","title":"x"})", kCapA, kInvalid,
       "unknown_group"},
      {"addTabs", R"({"taskId":"t1","token":"g1"})", kCapA, kInvalid, ""},
      {"addTabs", R"({"taskId":"t1","tabIds":[43]})", kCapA, kInvalid, ""},
      {"addTabs", R"({"taskId":"t1","token":"g1","tabIds":[]})", kCapA,
       kInvalid, ""},
      {"addTabs", R"({"taskId":"t1","token":"g9","tabIds":[43]})", kCapA,
       kInvalid, "unknown_group"},
      {"addTabs", R"({"taskId":"t1","token":"g1","tabIds":[43]})", kCapB,
       kUnknownTask, ""},
      {"removeTabs", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"removeTabs", R"({"taskId":"t1","tabIds":[]})", kCapA, kInvalid, ""},
      {"removeTabs", R"({"taskId":"t1","tabIds":[41]})", kCapB, kUnknownTask,
       ""},
      {"ungroup", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"ungroup", R"({"taskId":"t1","token":"g9"})", kCapA, kInvalid,
       "unknown_group"},
      {"ungroup", R"({"taskId":"t1","token":"g1"})", kCapB, kUnknownTask, ""},
      {"close", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"close", R"({"taskId":"t1","token":"g9"})", kCapA, kInvalid,
       "unknown_group"},
      {"close", R"({"taskId":"t1","token":"g1"})", kCapB, kUnknownTask, ""},
      // The user's Space, with or without a task beside it.
      {"list", R"({"spaceId":"default-space"})", kCapA, kUserSpace, ""},
      {"list", R"({"spaceId":"default-space","taskId":"t1"})", kCapA,
       kUserSpace, ""},
      {"create", R"({"spaceId":"default-space","tabIds":[1]})", kCapA,
       kUserSpace, ""},
      {"update", R"({"spaceId":"default-space","token":"g1"})", kCapA,
       kUserSpace, ""},
      {"addTabs", R"({"spaceId":"default-space","token":"g1","tabIds":[1]})",
       kCapA, kUserSpace, ""},
      {"removeTabs", R"({"spaceId":"default-space","tabIds":[1]})", kCapA,
       kUserSpace, ""},
      {"ungroup", R"({"spaceId":"default-space","token":"g1"})", kCapA,
       kUserSpace, ""},
      {"close", R"({"spaceId":"default-space","token":"g1"})", kCapA,
       kUserSpace, ""},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(std::string(c.verb) + " " + c.payload + " " + c.capability);
    const AgentVerbResult result =
        Run((std::string("agentSpace.tabGroups.") + c.verb).c_str(), c.payload,
            c.capability);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(c.code, result.code);
    EXPECT_EQ(c.reason, result.reason);
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac handleTabGroupsCreate (MR:925-943): the tabs into one new group,
// then the title and the colour given (the client's create takes neither:
// two more calls); {token}; create_failed when no
// group came of it.
TEST_F(AgentTabGroupsTest, CreateGroupsTheTabsNamesAndColoursIt) {
  Start();
  TaskRuns("t1", 300, Grouped());
  tabs_.next_group = 5;
  tabs_.calls.clear();
  const AgentVerbResult named =
      Run("agentSpace.tabGroups.create",
          R"({"taskId":"t1","tabIds":[43,41],"title":"Docs","color":"red"})");
  ASSERT_TRUE(named.ok);
  EXPECT_EQ(R"({"token":"g5"})", named.fields_json);
  EXPECT_EQ((std::vector<std::string>{"group_of 300 43,41",
                                      "group_rename 300 g5 Docs",
                                      "group_color 300 g5 red"}),
            Calls());
  tabs_.calls.clear();
  const AgentVerbResult plain =
      Run("agentSpace.tabGroups.create", R"({"taskId":"t1","tabIds":[43]})");
  ASSERT_TRUE(plain.ok);
  EXPECT_EQ(R"({"token":"g6"})", plain.fields_json);
  EXPECT_EQ(std::vector<std::string>{"group_of 300 43"}, Calls());
  tabs_.actions_succeed = false;
  tabs_.calls.clear();
  const AgentVerbResult refused =
      Run("agentSpace.tabGroups.create",
          R"({"taskId":"t1","tabIds":[43],"title":"Docs"})");
  EXPECT_FALSE(refused.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, refused.code);
  EXPECT_EQ(std::vector<std::string>{"group_of 300 43"}, Calls());
}

// Every tabIds entry must be a tab of the task's own Browser, or the whole
// request is refused and nothing changes: no call reaches a tab of the
// user's or of another task (possibly stricter
// than Mac, which hands the ids to its bridge for that window, MR:932-941).
TEST_F(AgentTabGroupsTest, ATabOutsideTheTasksBrowserRefusesTheWholeRequest) {
  Start();
  TaskRuns("t1", 300, Grouped());
  TabsSnapshot other;
  TabItem tab;
  tab.id = 51;
  tab.active = true;
  other.items = {tab};
  TaskRuns("t2", 301, other, kCapB);
  tabs_.calls.clear();
  // 1 is a tab of the user's Space (the fixture's first window), 51 of
  // capability B's task, 99 of nobody.
  for (const char* outside : {"1", "51", "99"}) {
    // The payload `head` names the outside tab last.
    const auto with = [outside](const char* head) {
      std::string payload = head;
      payload += outside;
      payload += "]}";
      return payload;
    };
    const std::pair<const char*, std::string> requests[] = {
        {"create", with(R"({"taskId":"t1","tabIds":[43,)")},
        {"addTabs", with(R"({"taskId":"t1","token":"g1","tabIds":[43,)")},
        {"removeTabs", with(R"({"taskId":"t1","tabIds":[41,)")}};
    for (const auto& [verb, payload] : requests) {
      SCOPED_TRACE(payload);
      const AgentVerbResult result =
          Run((std::string("agentSpace.tabGroups.") + verb).c_str(), payload);
      EXPECT_FALSE(result.ok);
      EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code);
      EXPECT_EQ("", result.reason);
    }
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac handleTabGroupsUpdate (MR:947-971): title, colour and collapsed,
// each optional and independent; ok with none of them.
TEST_F(AgentTabGroupsTest, UpdateChangesOnlyWhatItNames) {
  Start();
  TaskRuns("t1", 300, Grouped());
  tabs_.calls.clear();
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","title":"Mail"})")
                  .ok);
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","color":"green"})")
                  .ok);
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":true})")
                  .ok);
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":false,)"
                  R"("title":"","color":"grey"})")
                  .ok);
  ASSERT_TRUE(
      Run("agentSpace.tabGroups.update", R"({"taskId":"t1","token":"g1"})").ok);
  EXPECT_EQ((std::vector<std::string>{
                "group_rename 300 g1 Mail", "group_color 300 g1 green",
                "group_collapse 300 g1 1", "group_rename 300 g1 ",
                "group_color 300 g1 grey", "group_collapse 300 g1 0"}),
            Calls());
}

// Collapsing the group that holds every tab of the task's Browser: Mac's
// bridge opens a fresh foreground tab first (tab_groups_proxy.cc:1359-1361);
// the shared call would refuse. As the client composes it for the user's
// press: a new tab, then the collapse; none when the tab did not open.
TEST_F(AgentTabGroupsTest, CollapsingTheGroupOfEveryTabOpensANewTabFirst) {
  Start();
  TabsSnapshot all = Grouped();
  all.items.pop_back();  // 41 and 42, both in g1.
  TaskRuns("t1", 300, all);
  tabs_.calls.clear();
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":true})")
                  .ok);
  EXPECT_EQ((std::vector<std::string>{"open 300 ", "group_collapse 300 g1 1"}),
            Calls());
  tabs_.calls.clear();
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":false})")
                  .ok);
  EXPECT_EQ(std::vector<std::string>{"group_collapse 300 g1 0"}, Calls());
  tabs_.actions_succeed = false;
  tabs_.calls.clear();
  EXPECT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":true})")
                  .ok);
  EXPECT_EQ(std::vector<std::string>{"open 300 "}, Calls());
}

// Mac MR:974-1036: addTabs into the named group, removeTabs out of
// whichever group holds each, ungroup keeps the tabs, close closes the
// group and its tabs.
TEST_F(AgentTabGroupsTest, TheOtherVerbsActOnTheNamedGroupAndTabs) {
  Start();
  TaskRuns("t1", 300, Grouped());
  tabs_.calls.clear();
  ASSERT_TRUE(Run("agentSpace.tabGroups.addTabs",
                  R"({"taskId":"t1","token":"g1","tabIds":[43]})")
                  .ok);
  ASSERT_TRUE(Run("agentSpace.tabGroups.removeTabs",
                  R"({"taskId":"t1","tabIds":[42,43]})")
                  .ok);
  ASSERT_TRUE(
      Run("agentSpace.tabGroups.ungroup", R"({"taskId":"t1","token":"g1"})")
          .ok);
  ASSERT_TRUE(
      Run("agentSpace.tabGroups.close", R"({"taskId":"t1","token":"g1"})").ok);
  EXPECT_EQ(
      (std::vector<std::string>{"group_add 300 g1 43", "group_remove 300 42",
                                "group_remove 300 43", "group_ungroup 300 g1",
                                "group_close 300 g1"}),
      Calls());
}

// Mac callerMayControl (AgentSpaceRouter.swift:66-84): each verb of the
// caller's own task keeps it alive as the layout verbs do; another
// capability's keeps nothing alive.
TEST_F(AgentTabGroupsTest, TheVerbsKeepTheTaskAlive) {
  Start();
  TaskRuns("t1", 300, Grouped());
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.tabGroups.list", R"({"taskId":"t1"})", kCapB);
    ASSERT_TRUE(Run("agentSpace.tabGroups.list", R"({"taskId":"t1"})").ok);
  }
  EXPECT_EQ(std::vector<int64_t>{}, browsers_.closed);
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.tabGroups.list", R"({"taskId":"t1"})", kCapB);
  }
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac checks the owner only, never who holds control (MR:886-891): the
// verbs act while the user holds it too.
TEST_F(AgentTabGroupsTest, TheVerbsActWhileTheUserHoldsControl) {
  Start();
  TaskRuns("t1", 300, Grouped());
  ASSERT_TRUE(Run("agentSpace.handoff", R"({"taskId":"t1"})").ok);
  tabs_.calls.clear();
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","title":"Mine"})")
                  .ok);
  EXPECT_EQ(std::vector<std::string>{"group_rename 300 g1 Mine"}, Calls());
}

// The lock of a watched agent Space under the agent's control stops the
// USER's group actions (group_collapse in AgentLockAllowsPageAction,
// agent_lock.cc) and never the agent's verbs, which do not go through it.
TEST_F(AgentTabGroupsTest, TheUsersLockDoesNotStopTheAgentsVerbs) {
  Start();
  TaskRuns("t1", 300, Grouped());
  Page(first_, R"({"v":1,"type":"space_select","space_id":"agentspace-1"})");
  tabs_.calls.clear();
  Page(first_,
       R"({"v":1,"type":"group_collapse","guid":"g1","collapsed":true})");
  EXPECT_EQ(0, tabs_.CountCalls("group_collapse"));
  ASSERT_TRUE(Run("agentSpace.tabGroups.update",
                  R"({"taskId":"t1","token":"g1","collapsed":true})")
                  .ok);
  EXPECT_EQ(1, tabs_.CountCalls("group_collapse 300 g1 1"));
}

}  // namespace
}  // namespace phi_client
