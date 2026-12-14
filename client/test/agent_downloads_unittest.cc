// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.downloads.* on the agent's own task (Mac
// AgentSpaceRouter+Management.swift:1493-1608, the taskId path of
// withLayoutWindow, :866-893).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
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

// Two rows of DownloadsJsonForAgent (phi_framework_api.h:1119-1128), the
// newer first.
constexpr char kRows[] =
    R"([{"guid":"g-new","state":"in_progress","paused":false},)"
    R"({"guid":"g-old","state":"complete","paused":false}])";

// The framework's part the agent tasks use: grants every request, serves
// `rows` and records the download actions.
class DownloadingBrowsers : public AgentBrowsers {
 public:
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
  std::string DownloadsJson(int64_t window) override {
    asked.push_back(window);
    return rows;
  }
  bool DownloadActionByGuid(int64_t window,
                            const std::string& guid,
                            const std::string& action) override {
    actions.push_back(std::to_string(window) + " " + action + " " + guid);
    return known.count(guid) != 0;
  }

  uint64_t next_token = 7000;
  std::string rows = kRows;
  std::set<std::string> known = {"g-new", "g-old"};
  std::vector<int64_t> asked;
  std::vector<std::string> actions;
  std::vector<int64_t> closed;
};

class AgentDownloadsTest : public IncognitoSpaceTest {
 protected:
  AgentDownloadsTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
  }

  static AgentPrincipal Principal(const char* capability) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    return principal;
  }
  // A verb as the channel runs it on the UI thread, and its answer.
  AgentVerbResult Run(const char* type,
                      const std::string& payload,
                      const char* capability = kCapA) {
    auto answer = std::make_shared<std::optional<AgentVerbResult>>();
    controller_.agent_tasks()->RunAgentVerb(
        Principal(capability), type, payload,
        [answer](const AgentVerbResult& result) { *answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer->has_value()) << type << " was not answered";
    return answer->value_or(AgentVerbResult());
  }
  // A task `id` of kCapA whose Browser `window` came.
  void TaskRuns(const char* id, int64_t window) {
    controller_.agent_tasks()->RunAgentVerb(
        Principal(kCapA), "agentSpace.create",
        std::string(R"({"taskId":")") + id + "\"}",
        [](const AgentVerbResult&) {});
    tabs_.windows[window] = TabsSnapshot();
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }

  // The clock moves on; the posted tasks (the 10 s tick among them) run.
  void Pass(int64_t ms) {
    now_ms_ += ms;
    host_.RunTasks();
  }

  DownloadingBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
};

// Mac handleDownloadsList (MR:1546-1560): the downloads of the profile of
// the task's window, newest first. The framework's rows are passed on.
TEST_F(AgentDownloadsTest, ListAnswersTheRowsOfTheTasksBrowser) {
  Start();
  TaskRuns("t1", 300);
  const AgentVerbResult list =
      Run("agentSpace.downloads.list", R"({"taskId":"t1"})");
  ASSERT_TRUE(list.ok);
  EXPECT_EQ(
      R"({"downloads":[{"guid":"g-new","paused":false,"state":"in_progress"},)"
      R"({"guid":"g-old","paused":false,"state":"complete"}]})",
      list.fields_json);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.asked);
}

// Mac handleDownloadsGet (MR:1562-1576): one download by guid, an unknown
// one the failure unknown_download (a reason the closed table folds into
// invalid_payload, Windows phi_verb_registry.cc:69).
TEST_F(AgentDownloadsTest, GetAnswersOneRowAndNamesAnUnknownGuid) {
  Start();
  TaskRuns("t1", 300);
  const AgentVerbResult found =
      Run("agentSpace.downloads.get", R"({"taskId":"t1","guid":"g-old"})");
  ASSERT_TRUE(found.ok);
  EXPECT_EQ(
      R"({"download":{"guid":"g-old","paused":false,"state":"complete"}})",
      found.fields_json);

  const AgentVerbResult unknown =
      Run("agentSpace.downloads.get", R"({"taskId":"t1","guid":"g-gone"})");
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, unknown.code);
  EXPECT_EQ("unknown_download", unknown.reason);
}

// Mac downloadAction (MR:1527-1544) and its four handlers (:1578-1608): the
// action goes to the download of the task's window, and the answer echoes
// the guid at once, also one nothing has ("the control is asynchronous
// inside Chromium"). Windows answers unknown_download instead
// (phi_verbs_window.cc:959-962); Mac wins.
TEST_F(AgentDownloadsTest, EachActionPassesItsOwnWordOnAndEchoesTheGuid) {
  Start();
  TaskRuns("t1", 300);
  for (const char* action : {"pause", "resume", "cancel", "remove"}) {
    for (const char* guid : {"g-new", "g-gone"}) {
      browsers_.actions.clear();
      const std::string type = std::string("agentSpace.downloads.") + action;
      const AgentVerbResult result =
          Run(type.c_str(),
              std::string(R"({"taskId":"t1","guid":")") + guid + "\"}");
      ASSERT_TRUE(result.ok) << type << " " << guid;
      EXPECT_EQ(std::string(R"({"guid":")") + guid + "\"}", result.fields_json);
      EXPECT_EQ(
          std::vector<std::string>{std::string("300 ") + action + " " + guid},
          browsers_.actions);
    }
  }
}

// Only those four ever reach the framework: an agent never opens or shows a
// file (phi_framework_api.h:1130-1138).
TEST_F(AgentDownloadsTest, NoOtherActionNameReachesTheFramework) {
  Start();
  TaskRuns("t1", 300);
  for (const char* action : {"open", "show", "Pause", "retry", ""}) {
    const std::string type = std::string("agentSpace.downloads.") + action;
    const AgentVerbResult result =
        Run(type.c_str(), R"({"taskId":"t1","guid":"g-new"})");
    ASSERT_FALSE(result.ok) << type;
    EXPECT_EQ(AgentErrorCode::kUnknownVerb, result.code) << type;
  }
  EXPECT_TRUE(browsers_.actions.empty());
  EXPECT_TRUE(browsers_.asked.empty());
}

// Mac's guards in Mac's order: the verb's own guid (get and the actions,
// MR:1530, :1563), the user's Space (MR:870-872; no switch is set here, so
// it reads as off), a taskId (MR:887), the caller's own
// task (unknown_task, MR:888), which needs a Browser (MR:814-820). Nothing
// reaches the framework.
TEST_F(AgentDownloadsTest, EachVerbChecksItsGuidThenTheTask) {
  Start();
  TaskRuns("t1", 300);
  controller_.agent_tasks()->RunAgentVerb(Principal(kCapA), "agentSpace.create",
                                          R"({"taskId":"spawning"})",
                                          [](const AgentVerbResult&) {});
  constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;
  constexpr AgentErrorCode kUnknownTask = AgentErrorCode::kUnknownTask;
  constexpr AgentErrorCode kUserSpace =
      AgentErrorCode::kUserSpaceOperationsDisabled;
  struct Case {
    const char* payload;
    const char* capability;
    AgentErrorCode code;
  };
  // Every verb.
  const Case all[] = {
      {R"({"guid":"g-new"})", kCapA, kInvalid},
      {R"({"guid":"g-new","taskId":1})", kCapA, kInvalid},
      {R"({"guid":"g-new","spaceId":"s"})", kCapA, kUserSpace},
      {R"({"guid":"g-new","spaceId":"s","taskId":"t1"})", kCapA, kUserSpace},
      {R"({"guid":"g-new","taskId":"t1"})", kCapB, kUnknownTask},
      {R"({"guid":"g-new","taskId":"nope"})", kCapA, kUnknownTask},
      {R"({"guid":"g-new","taskId":"spawning"})", kCapA, kUnknownTask},
  };
  // get and the four actions need a guid, before anything else.
  const Case guid[] = {
      {R"({"taskId":"t1"})", kCapA, kInvalid},
      {R"({"taskId":"t1","guid":7})", kCapA, kInvalid},
      {R"({"spaceId":"s"})", kCapA, kInvalid},
      {R"({"taskId":"nope"})", kCapB, kInvalid},
  };
  const auto refused = [this](const std::string& verb, const Case& c) {
    const AgentVerbResult result =
        Run(("agentSpace.downloads." + verb).c_str(), c.payload, c.capability);
    ASSERT_FALSE(result.ok) << verb << " " << c.payload;
    EXPECT_EQ(c.code, result.code) << verb << " " << c.payload;
    EXPECT_EQ("", result.reason) << verb << " " << c.payload;
  };
  for (const char* verb :
       {"list", "get", "pause", "resume", "cancel", "remove"}) {
    refused(verb, {"[]", kCapA, kInvalid});
    for (const Case& c : all) {
      refused(verb, c);
    }
    if (std::string(verb) != "list") {
      for (const Case& c : guid) {
        refused(verb, c);
      }
    }
  }
  EXPECT_TRUE(browsers_.actions.empty());
  EXPECT_TRUE(browsers_.asked.empty());
}

// Mac callerMayControl (AgentSpaceRouter.swift:66-84): each verb of the
// caller's own task keeps it alive; another capability's keeps nothing alive.
TEST_F(AgentDownloadsTest, TheVerbsKeepTheTaskAlive) {
  Start();
  TaskRuns("t1", 300);
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.downloads.list", R"({"taskId":"t1"})", kCapB);
    ASSERT_TRUE(Run("agentSpace.downloads.list", R"({"taskId":"t1"})").ok);
  }
  EXPECT_EQ(std::vector<int64_t>{}, browsers_.closed);
  for (int i = 0; i < 15; ++i) {
    Pass(10'000);
    Run("agentSpace.downloads.list", R"({"taskId":"t1"})", kCapB);
  }
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac checks the owner only, never who holds control (MR:886-891).
TEST_F(AgentDownloadsTest, TheVerbsActWhileTheUserHoldsControl) {
  Start();
  TaskRuns("t1", 300);
  ASSERT_TRUE(Run("agentSpace.handoff", R"({"taskId":"t1"})").ok);
  ASSERT_TRUE(
      Run("agentSpace.downloads.cancel", R"({"taskId":"t1","guid":"g-new"})")
          .ok);
  EXPECT_EQ(std::vector<std::string>{"300 cancel g-new"}, browsers_.actions);
}

// Mac DataCoreAppBridges.swift:86-99:
// an agent task of a Profile the replace removes refuses it, by the task's
// Profile; nothing is taken off then. A task of a Profile that stays does
// not.
TEST_F(AgentDownloadsTest, AnAgentTaskOfARemovedProfileRefusesTheReplace) {
  Start();
  TaskRuns("t1", 300);
  const size_t closes = host_.forced_closes.size();
  EXPECT_EQ(std::optional<std::string>("agent_running"),
            controller_.TakeSpacesOffForReplace({"Profile 9", "Default"}));
  EXPECT_EQ(closes, host_.forced_closes.size());
  EXPECT_NE(std::optional<std::string>("agent_running"),
            controller_.TakeSpacesOffForReplace({"Profile 9"}));
}

}  // namespace
}  // namespace phi_client
