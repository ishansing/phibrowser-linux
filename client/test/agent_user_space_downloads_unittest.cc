// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.downloads.* called with a spaceId
// observe and control the downloads of that user Space's normal window
// while "Allow agents to operate your Spaces" is on (Mac downloadAction and
// its handlers, AgentSpaceRouter+Management.swift:1589-1665, over
// withLayoutWindow :923-951 and spaceWindow :889-903). A download is not a tab:
// no drive context is set (Windows' download rows are kVerbPlain,
// phi_verb_registry.cc:1948-1982; the framework gates no download call,
// phi_framework_api.h:1773-1811).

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

// Two rows of DownloadsJsonForAgent (phi_framework_api.h:1246-1257), the
// newer first.
constexpr char kRows[] =
    R"([{"guid":"g-new","state":"in_progress","paused":false},)"
    R"({"guid":"g-old","state":"complete","paused":false}])";

// The framework's part the agent tasks use: grants every request, serves
// `rows` and records which window was asked and each download action.
class DownloadingBrowsers : public AgentBrowsers {
 public:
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
  std::string DownloadsJson(int64_t window) override {
    asked.push_back(window);
    return kRows;
  }
  bool DownloadActionByGuid(int64_t window,
                            const std::string& guid,
                            const std::string& action) override {
    actions.push_back(std::to_string(window) + " " + action + " " + guid);
    return guid == "g-new" || guid == "g-old";
  }

  uint64_t next_token = 7000;
  std::vector<int64_t> asked;
  std::vector<std::string> actions;
};

// The switch; records every drive context, which no download verb sets.
class SwitchTabs : public UserSpaceTabs {
 public:
  std::optional<AgentErrorCode> UserSpaceRefusal() override {
    return on ? std::nullopt : std::optional<AgentErrorCode>(kDisabled);
  }
  void SetAgentDriveContext(const std::string& tag) override {
    drives.push_back(tag);
  }
  void OpenTabBypassingRouting(int64_t, const std::string&) override {}
  int32_t ActiveTab(int64_t) override { return -1; }
  bool ActivateTab(int64_t, int32_t) override { return false; }

  bool on = false;
  std::vector<std::string> drives;
};

class AgentUserSpaceDownloadsTest : public IncognitoSpaceTest {
 protected:
  AgentUserSpaceDownloadsTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetUserSpaceTabs(&switch_);
  }

  AgentVerbResult Run(const std::string& verb, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    principal.connection = 4;
    auto answer = std::make_shared<std::optional<AgentVerbResult>>();
    controller_.agent_tasks()->RunAgentVerb(
        principal, "agentSpace.downloads." + verb, payload,
        [answer](const AgentVerbResult& result) { *answer = result; });
    host_.RunTasks();
    EXPECT_TRUE(answer->has_value()) << verb << " was not answered";
    return answer->value_or(AgentVerbResult());
  }

  // An agent task "t1" whose Browser 300 came (the agent Space
  // "agentspace-1").
  void AgentTaskRuns() {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    controller_.agent_tasks()->RunAgentVerb(principal, "agentSpace.create",
                                            R"({"taskId":"t1"})",
                                            [](const AgentVerbResult&) {});
    tabs_.windows[300] = TabsSnapshot();
    framework_.Create({.window = 300,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }

  DownloadingBrowsers browsers_;
  SwitchTabs switch_;
};

constexpr const char* kVerbs[] = {"list",   "get",    "pause",
                                  "resume", "cancel", "remove"};

// Mac (downloadAction :1593-1595, handleDownloadsGet :1622-1623,
// withLayoutWindow :928-929): with the switch off every verb on a spaceId
// answers user_space_operations_disabled, after the verb's own guid and
// before any window is looked for. Nothing reaches the framework.
TEST_F(AgentUserSpaceDownloadsTest, SwitchOffRefusesAfterTheGuid) {
  Start();
  for (const char* verb : kVerbs) {
    SCOPED_TRACE(verb);
    const AgentVerbResult off =
        Run(verb, R"({"spaceId":"default-space","guid":"g-new"})");
    EXPECT_FALSE(off.ok);
    EXPECT_EQ(kDisabled, off.code);
    if (std::string(verb) != "list") {
      const AgentVerbResult no_guid = Run(verb, R"({"spaceId":"nope"})");
      EXPECT_FALSE(no_guid.ok);
      EXPECT_EQ(kInvalid, no_guid.code);
    }
  }
  switch_.on = true;
  for (const char* verb : {"get", "pause", "resume", "cancel", "remove"}) {
    SCOPED_TRACE(verb);
    const AgentVerbResult no_guid =
        Run(verb, R"({"spaceId":"default-space","guid":7})");
    EXPECT_FALSE(no_guid.ok);
    EXPECT_EQ(kInvalid, no_guid.code);
  }
  EXPECT_EQ(std::vector<int64_t>{}, browsers_.asked);
  EXPECT_EQ(std::vector<std::string>{}, browsers_.actions);
}

// Mac handleDownloadsList (:1607-1619): the downloads of the profile of
// the Space's normal window, newest first, the framework's rows passed on.
// A read: no drive context.
TEST_F(AgentUserSpaceDownloadsTest, ListReadsTheUserSpacesWindow) {
  Start();
  switch_.on = true;
  const AgentVerbResult list = Run("list", R"({"spaceId":"default-space"})");
  ASSERT_TRUE(list.ok) << list.reason;
  EXPECT_EQ(
      R"({"downloads":[{"guid":"g-new","paused":false,"state":"in_progress"},)"
      R"({"guid":"g-old","paused":false,"state":"complete"}]})",
      list.fields_json);
  EXPECT_EQ(std::vector<int64_t>{100}, browsers_.asked);
  EXPECT_EQ(std::vector<std::string>{}, switch_.drives);
}

// Mac handleDownloadsGet (:1621-1634): one download by guid from the
// user's window; an unknown one is unknown_download.
TEST_F(AgentUserSpaceDownloadsTest, GetAnswersOneRowAndNamesAnUnknownGuid) {
  Start();
  switch_.on = true;
  const AgentVerbResult found =
      Run("get", R"({"spaceId":"default-space","guid":"g-old"})");
  ASSERT_TRUE(found.ok) << found.reason;
  EXPECT_EQ(
      R"({"download":{"guid":"g-old","paused":false,"state":"complete"}})",
      found.fields_json);
  const AgentVerbResult unknown =
      Run("get", R"({"spaceId":"default-space","guid":"g-gone"})");
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(kInvalid, unknown.code);
  EXPECT_EQ("unknown_download", unknown.reason);
  EXPECT_EQ((std::vector<int64_t>{100, 100}), browsers_.asked);
  EXPECT_EQ(std::vector<std::string>{}, switch_.drives);
}

// Mac downloadAction (:1589-1604) and its four handlers (:1636-1665): the
// action goes to the user's window, the answer echoes the guid at once,
// also for one nothing has (the control is asynchronous). remove drops the
// row only, the file stays (:1657-1658; the framework's call refuses open
// and show, phi_framework_api.h:1259-1264). No drive context: a download
// is not a tab.
TEST_F(AgentUserSpaceDownloadsTest, EachActionReachesTheUsersWindow) {
  Start();
  switch_.on = true;
  for (const char* action : {"pause", "resume", "cancel", "remove"}) {
    for (const char* guid : {"g-new", "g-gone"}) {
      SCOPED_TRACE(std::string(action) + " " + guid);
      browsers_.actions.clear();
      const AgentVerbResult result =
          Run(action, std::string(R"({"spaceId":"default-space","guid":")") +
                          guid + "\"}");
      ASSERT_TRUE(result.ok) << result.reason;
      EXPECT_EQ(std::string(R"({"guid":")") + guid + "\"}", result.fields_json);
      EXPECT_EQ(
          std::vector<std::string>{std::string("100 ") + action + " " + guid},
          browsers_.actions);
    }
  }
  EXPECT_EQ(std::vector<std::string>{}, switch_.drives);
}

// Mac spaceWindow (:889-903) and withLayoutWindow (:944-946): no normal
// window of the Space answers space_not_open, or window_not_open for a
// windowId; windowId narrows to that Browser of the Space. An agent Space
// (:891) and the Incognito Space, whose Browser is no normal window (:893;
// it does not count), answer the same. Nothing reaches the framework.
TEST_F(AgentUserSpaceDownloadsTest, OnlyANormalWindowOfAUserSpaceIsATarget) {
  Start();
  AgentTaskRuns();
  NewIncognitoSpace(first_, 100);
  Arrives(101);
  switch_.on = true;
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
    for (const char* verb : kVerbs) {
      SCOPED_TRACE(std::string(verb) + " " + c.payload);
      std::string payload = c.payload;
      payload.insert(payload.size() - 1, R"(,"guid":"g-new")");
      const AgentVerbResult result = Run(verb, payload);
      EXPECT_FALSE(result.ok);
      EXPECT_EQ(c.code, result.code);
      EXPECT_EQ("", result.reason);
    }
  }
  EXPECT_EQ(std::vector<int64_t>{}, browsers_.asked);
  EXPECT_EQ(std::vector<std::string>{}, browsers_.actions);
  // The windowId of the Space's own Browser is that window.
  ASSERT_TRUE(
      Run("pause", R"({"spaceId":"default-space","windowId":100,"guid":"g"})")
          .ok);
  EXPECT_EQ(std::vector<std::string>{"100 pause g"}, browsers_.actions);
}

// Mac withLayoutWindow (:928, :948-950): a spaceId takes the user's path
// even next to a taskId; a taskId alone keeps the task's path
// with the switch on, without a drive context.
TEST_F(AgentUserSpaceDownloadsTest, TheTaskPathIsUnchanged) {
  Start();
  AgentTaskRuns();
  switch_.on = true;
  ASSERT_TRUE(Run("cancel", R"({"taskId":"t1","guid":"g-new"})").ok);
  ASSERT_TRUE(Run("list", R"({"taskId":"t1"})").ok);
  ASSERT_TRUE(
      Run("cancel", R"({"taskId":"t1","spaceId":"default-space","guid":"g"})")
          .ok);
  EXPECT_EQ((std::vector<std::string>{"300 cancel g-new", "100 cancel g"}),
            browsers_.actions);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.asked);
  const AgentVerbResult unknown = Run("list", R"({"taskId":"nope"})");
  EXPECT_FALSE(unknown.ok);
  EXPECT_EQ(AgentErrorCode::kUnknownTask, unknown.code);
  EXPECT_EQ(std::vector<std::string>{}, switch_.drives);
}

}  // namespace
}  // namespace phi_client
