// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.splitView.* on the agent's own task, two panes only
// (Mac AgentSpaceRouter+Management.swift:1038-1147, MR below, the taskId
// path of withLayoutWindow :866-893).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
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

class AgentSplitViewTest : public IncognitoSpaceTest {
 protected:
  AgentSplitViewTest() {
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
  // Tabs 41 (active), 42, 43, 44, 45; 43 and 44 are the stacked split "s1"
  // at 0.3; 45 is in the group "g1".
  static TabsSnapshot Paired() {
    TabsSnapshot snapshot;
    for (int32_t id : {41, 42, 43, 44, 45}) {
      TabItem tab;
      tab.id = id;
      tab.url = "file:///page" + std::to_string(id) + ".html";
      tab.active = id == 41;
      tab.split_id = id == 43 || id == 44 ? "s1" : "";
      tab.group_id = id == 45 ? "g1" : "";
      snapshot.items.push_back(tab);
    }
    TabSplit split;
    split.id = "s1";
    split.horizontal = true;
    split.tabs = {43, 44};
    snapshot.splits = {split};
    snapshot.split_fractions = {{0.3, 0.7}};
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
  // A verb of the task "t1" with `fields` added to its payload.
  AgentVerbResult Verb(const char* verb, const std::string& fields) {
    return Run(
        (std::string("agentSpace.splitView.") + verb).c_str(),
        R"({"taskId":"t1")" + (fields.empty() ? "" : "," + fields) + "}");
  }

  GrantingBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
};

// Mac handleSplitViewList (MR:1043-1060): every split with its panes in
// slot order, their count, the first two as primary and secondary, the
// layout, each pane's share and the first pane's as the ratio.
TEST_F(AgentSplitViewTest, ListAnswersMacsWholeShapeForAPair) {
  Start();
  TaskRuns("t1", 300, Paired());
  const AgentVerbResult list = Verb("list", "");
  ASSERT_TRUE(list.ok);
  EXPECT_EQ(R"({"splits":[{"fractions":[0.3,0.7],"layout":"horizontal",)"
            R"("paneCount":2,"primaryTabId":43,"ratio":0.3,)"
            R"("secondaryTabId":44,"splitId":"s1","tabIds":[43,44]}]})",
            list.fields_json);
  // A snapshot without the shares (none in the test's): equal ones.
  tabs_.windows[300].split_fractions.clear();
  const AgentVerbResult equal = Verb("list", "");
  ASSERT_TRUE(equal.ok);
  EXPECT_NE(std::string::npos,
            equal.fields_json.find(R"("fractions":[0.5,0.5])"));
  EXPECT_NE(std::string::npos, equal.fields_json.find(R"("ratio":0.5)"));
  // A Browser the framework no longer knows has no split (Mac: no state,
  // :1046).
  tabs_.windows.erase(300);
  const AgentVerbResult gone = Verb("list", "");
  ASSERT_TRUE(gone.ok);
  EXPECT_EQ(R"({"splits":[]})", gone.fields_json);
}

// Mac's guards in Mac's order (MR:1043-1147, :866-893): the verb's own
// fields (invalid: the ids' shape, two to four of them, none twice, the
// layout's name; the splitId), then Linux's two-pane limit,
// then the user's Space, a taskId, the caller's own task,
// then the split (unknown_split) and the shares (fraction_count_mismatch).
// Mac's names ride invalid_payload's reason, as tabGroups' unknown_group
// does. Nothing reaches the tabs.
TEST_F(AgentSplitViewTest, EachVerbChecksItsPayloadThenTheTaskThenTheSplit) {
  Start();
  TaskRuns("t1", 300, Paired());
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
  constexpr char kWider[] = "wider_split_not_supported";
  const Case cases[] = {
      {"list", "[]", kCapA, kInvalid, ""},
      {"list", "{}", kCapA, kInvalid, ""},
      {"list", R"({"taskId":"t1"})", kCapB, kUnknownTask, ""},
      {"create", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,41]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,"42"]})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","primaryTabId":41})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","secondaryTabId":41})", kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","primaryTabId":41,"secondaryTabId":41})",
       kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,42,43,44,45]})", kCapA,
       kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,42],"layout":"diagonal"})",
       kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,42,45],"layout":"grid"})",
       kCapA, kInvalid, ""},
      {"create", R"({"taskId":"t1","tabIds":[41,42,45]})", kCapA, kInvalid,
       kWider},
      {"create", R"({"taskId":"t1","tabIds":[41,42,45,1]})", kCapA, kInvalid,
       kWider},
      {"create", R"({"taskId":"t1","tabIds":[41,42,45]})", kCapB, kInvalid,
       kWider},
      {"create", R"({"taskId":"t1","tabIds":[41,42]})", kCapB, kUnknownTask,
       ""},
      {"create", R"({"tabIds":[41,42]})", kCapA, kInvalid, ""},
      {"update", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"update", R"({"taskId":"t1","splitId":7})", kCapA, kInvalid, ""},
      {"update", R"({"taskId":"t1","splitId":"s1","layout":"grid"})", kCapA,
       kInvalid, ""},
      {"update", R"({"taskId":"t1","splitId":"s9","layout":"grid"})", kCapB,
       kInvalid, ""},
      {"update", R"({"taskId":"t1","splitId":"s1","ratio":0.5})", kCapB,
       kUnknownTask, ""},
      {"update", R"({"taskId":"t1","splitId":"s9","ratio":0.5})", kCapA,
       kInvalid, "unknown_split"},
      {"update", R"({"taskId":"t1","splitId":"s1","fractions":[1]})", kCapA,
       kInvalid, "fraction_count_mismatch"},
      {"update",
       R"({"taskId":"t1","splitId":"s1","fractions":[1,1,1],"ratio":0.5})",
       kCapA, kInvalid, "fraction_count_mismatch"},
      {"swap", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"swap", R"({"taskId":"t1","splitId":"s9"})", kCapA, kInvalid,
       "unknown_split"},
      {"swap", R"({"taskId":"t1","splitId":"s1"})", kCapB, kUnknownTask, ""},
      {"remove", R"({"taskId":"t1"})", kCapA, kInvalid, ""},
      {"remove", R"({"taskId":"t1","splitId":"s9"})", kCapA, kInvalid,
       "unknown_split"},
      {"remove", R"({"taskId":"t1","splitId":"s1"})", kCapB, kUnknownTask, ""},
      // The user's Space, with or without a task beside it.
      {"list", R"({"spaceId":"default-space"})", kCapA, kUserSpace, ""},
      {"list", R"({"spaceId":"default-space","taskId":"t1"})", kCapA,
       kUserSpace, ""},
      {"create", R"({"spaceId":"default-space","tabIds":[1,2]})", kCapA,
       kUserSpace, ""},
      {"update", R"({"spaceId":"default-space","splitId":"s1"})", kCapA,
       kUserSpace, ""},
      {"swap", R"({"spaceId":"default-space","splitId":"s1"})", kCapA,
       kUserSpace, ""},
      {"remove", R"({"spaceId":"default-space","splitId":"s1"})", kCapA,
       kUserSpace, ""},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(std::string(c.verb) + " " + c.payload + " " + c.capability);
    const AgentVerbResult result =
        Run((std::string("agentSpace.splitView.") + c.verb).c_str(), c.payload,
            c.capability);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(c.code, result.code);
    EXPECT_EQ(c.reason, result.reason);
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac handleSplitViewCreate (MR:1068-1090) and its bridge (tabs_proxy.cc:
// 2577-2735): the panes in the requested order, the second moved to stand
// right after the first and into the first's group (ArrangeAroundAnchor;
// PlaceRightAfter), the layout named (vertical by default); {splitId}.
TEST_F(AgentSplitViewTest, CreateSplitsThePairInTheRequestedOrder) {
  Start();
  TaskRuns("t1", 300, Paired());
  tabs_.next_split = 5;
  tabs_.calls.clear();
  // 42 already stands right after 41, in no group: no move.
  const AgentVerbResult side = Verb("create", R"("tabIds":[41,42])");
  ASSERT_TRUE(side.ok);
  EXPECT_EQ(R"({"splitId":"s5"})", side.fields_json);
  EXPECT_EQ(std::vector<std::string>{"split 300 41 42"}, Calls());
  // The pair-era shape, stacked, the primary right of its secondary: the
  // secondary moves after it.
  tabs_.calls.clear();
  const AgentVerbResult stacked =
      Verb("create",
           R"("primaryTabId":42,"secondaryTabId":41,"layout":"horizontal")");
  ASSERT_TRUE(stacked.ok);
  EXPECT_EQ(R"({"splitId":"s6"})", stacked.fields_json);
  EXPECT_EQ((std::vector<std::string>{"after 300 41 42 ",
                                      "split 300 41 42 horizontal"}),
            Calls());
  // tabIds wins over the pair-era fields; the second joins the first's group.
  tabs_.calls.clear();
  ASSERT_TRUE(Verb("create",
                   R"("tabIds":[45,42],"primaryTabId":41,"secondaryTabId":42,)"
                   R"("layout":"vertical")")
                  .ok);
  EXPECT_EQ("after 300 42 45 g1", Calls().at(0));
}

// Mac's bridge never changes the active tab: the active pane pivots, and
// with no active pane the first pivots and the prior active tab is
// activated again (tabs_proxy.cc:2682-2694, :2724-2733). The shared call
// activates its `primary` (phi_framework_impl.cc:2476-2478).
TEST_F(AgentSplitViewTest, CreateLeavesTheActiveTabActive) {
  Start();
  TaskRuns("t1", 300, Paired());
  // The secondary is the active tab: it is the call's primary.
  tabs_.calls.clear();
  ASSERT_TRUE(Verb("create", R"("tabIds":[42,41])").ok);
  EXPECT_EQ((std::vector<std::string>{"after 300 41 42 ", "split 300 41 42"}),
            Calls());
  // Neither is active: the active tab is activated again after.
  tabs_.calls.clear();
  ASSERT_TRUE(Verb("create", R"("tabIds":[45,42])").ok);
  EXPECT_EQ((std::vector<std::string>{"after 300 42 45 g1", "split 300 45 42",
                                      "activate 300 41"}),
            Calls());
}

// Mac answers create_failed when its bridge makes no split: a tab not in
// the window (tabs_proxy.cc:2650-2652; for Linux any tab not of the task's
// own Browser, before any call, as tabGroups' verbs refuse one), a tab
// already split (:2654-2657), a refusal.
TEST_F(AgentSplitViewTest, CreateFailsWhenNoSplitCanBeMade) {
  Start();
  TaskRuns("t1", 300, Paired());
  TabsSnapshot other;
  TabItem tab;
  tab.id = 51;
  tab.active = true;
  other.items = {tab};
  TaskRuns("t2", 301, other, kCapB);
  tabs_.calls.clear();
  // 1 is a tab of the user's Space, 51 of capability B's task, 99 of
  // nobody, 43 already split.
  for (const char* ids : {"[41,1]", "[51,41]", "[41,99]", "[41,43]"}) {
    SCOPED_TRACE(ids);
    const AgentVerbResult result =
        Verb("create", std::string(R"("tabIds":)") + ids);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(AgentErrorCode::kCreateFailed, result.code);
  }
  EXPECT_EQ(std::vector<std::string>{}, Calls());
  // A refused move: no split (its order would be the strip's).
  tabs_.moves_after_succeed = false;
  const AgentVerbResult unmoved = Verb("create", R"("tabIds":[42,41])");
  EXPECT_FALSE(unmoved.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, unmoved.code);
  EXPECT_EQ(0, tabs_.CountCalls("split "));
  // The framework makes none.
  tabs_.actions_succeed = false;
  tabs_.calls.clear();
  const AgentVerbResult refused = Verb("create", R"("tabIds":[41,42])");
  EXPECT_FALSE(refused.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, refused.code);
  EXPECT_EQ(std::vector<std::string>{"split 300 41 42"}, Calls());
  // No Browser in the framework: window_unavailable (Mac :1084).
  tabs_.windows.erase(300);
  const AgentVerbResult gone = Verb("create", R"("tabIds":[41,42])");
  EXPECT_FALSE(gone.ok);
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, gone.code);
  EXPECT_EQ("window_unavailable", gone.reason);
}

// Mac handleSplitViewUpdate (MR:1096-1123) with updateSplitFractions and
// updateSplitRatio (BrowserState+Split.swift:1032-1055): fractions (one per
// pane, normalised, equal shares when unusable) win over ratio (clamped to
// [0,1]); then the layout; ok with none.
TEST_F(AgentSplitViewTest, UpdateSetsTheSharesThenTheLayout) {
  Start();
  TaskRuns("t1", 300, Paired());
  struct Case {
    const char* fields;
    std::vector<std::string> calls;
  };
  const Case cases[] = {
      {R"("splitId":"s1","ratio":0.3)", {"ratio 300 s1 0.3"}},
      {R"("splitId":"s1","ratio":1)", {"ratio 300 s1 1"}},
      {R"("splitId":"s1","ratio":1.7)", {"ratio 300 s1 1"}},
      {R"("splitId":"s1","ratio":-2)", {"ratio 300 s1 0"}},
      {R"("splitId":"s1","fractions":[1,3])", {"ratio 300 s1 0.25"}},
      {R"("splitId":"s1","fractions":[1,3],"ratio":0.9)",
       {"ratio 300 s1 0.25"}},
      {R"("splitId":"s1","fractions":[0,0])", {"ratio 300 s1 0.5"}},
      {R"("splitId":"s1","fractions":[2,-1])", {"ratio 300 s1 0.5"}},
      {R"("splitId":"s1","fractions":["a",1],"ratio":0.4)",
       {"ratio 300 s1 0.4"}},
      {R"("splitId":"s1","layout":"vertical")", {"layout 300 s1 vertical"}},
      {R"("splitId":"s1","ratio":0.6,"layout":"horizontal")",
       {"ratio 300 s1 0.6", "layout 300 s1 horizontal"}},
      {R"("splitId":"s1")", {}},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.fields);
    tabs_.calls.clear();
    const AgentVerbResult result = Verb("update", c.fields);
    EXPECT_TRUE(result.ok);
    EXPECT_EQ(c.calls, Calls());
  }
}

// A split wider than a pair (the framework may hold one; the client makes
// none) takes fractions of its own count and no ratio (MR:1110-1118).
TEST_F(AgentSplitViewTest, ARatioNeedsAPair) {
  Start();
  TabsSnapshot wide = Paired();
  wide.splits[0].tabs = {43, 44, 45};
  wide.split_fractions = {{0.2, 0.3, 0.5}};
  TaskRuns("t1", 300, wide);
  tabs_.calls.clear();
  const AgentVerbResult ratio = Verb("update", R"("splitId":"s1","ratio":0.5)");
  EXPECT_FALSE(ratio.ok);
  EXPECT_EQ("ratio_requires_pair", ratio.reason);
  const AgentVerbResult pair =
      Verb("update", R"("splitId":"s1","fractions":[1,1])");
  EXPECT_FALSE(pair.ok);
  EXPECT_EQ("fraction_count_mismatch", pair.reason);
  EXPECT_EQ(std::vector<std::string>{}, Calls());
}

// Mac handleSplitViewSwap and handleSplitViewRemove (MR:1126-1147): the
// split named; remove leaves its tabs open.
TEST_F(AgentSplitViewTest, SwapAndRemoveActOnTheNamedSplit) {
  Start();
  TaskRuns("t1", 300, Paired());
  tabs_.calls.clear();
  ASSERT_TRUE(Verb("swap", R"("splitId":"s1")").ok);
  ASSERT_TRUE(Verb("remove", R"("splitId":"s1")").ok);
  EXPECT_EQ((std::vector<std::string>{"reverse 300 s1", "unsplit 300 s1"}),
            Calls());
}

// Mac callerMayControl (AgentSpaceRouter.swift:66-84): each verb of the
// caller's own task keeps it alive; another capability's keeps nothing
// alive.
TEST_F(AgentSplitViewTest, TheVerbsKeepTheTaskAlive) {
  Start();
  TaskRuns("t1", 300, Paired());
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.splitView.list", R"({"taskId":"t1"})", kCapB);
    ASSERT_TRUE(Verb("list", "").ok);
  }
  EXPECT_EQ(std::vector<int64_t>{}, browsers_.closed);
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.splitView.list", R"({"taskId":"t1"})", kCapB);
  }
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac checks the owner only, never who holds control (MR:886-891).
TEST_F(AgentSplitViewTest, TheVerbsActWhileTheUserHoldsControl) {
  Start();
  TaskRuns("t1", 300, Paired());
  ASSERT_TRUE(Run("agentSpace.handoff", R"({"taskId":"t1"})").ok);
  tabs_.calls.clear();
  ASSERT_TRUE(Verb("swap", R"("splitId":"s1")").ok);
  EXPECT_EQ(std::vector<std::string>{"reverse 300 s1"}, Calls());
}

}  // namespace
}  // namespace phi_client
