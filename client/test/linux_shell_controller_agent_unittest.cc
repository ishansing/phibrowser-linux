// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent tasks in the shell controller: the task verbs on
// the fakes, and an agent task's Browser as a hidden instance of the Phi
// window used last that nothing of the user's window ever shows.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_tasks.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kCtrl;
using incognito_space_test::kVk1;
using phi_framework::ShellId;
using phi_framework::WindowKind;

constexpr char kCapA[] = "capability-a";
constexpr char kCapB[] = "capability-b";

// The framework's part the agent tasks use.
class FakeAgentBrowsers : public AgentBrowsers {
 public:
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  void SetAgentMode(int64_t window, bool enabled) override {
    modes.emplace_back(window, enabled);
  }
  std::vector<std::pair<int64_t, bool>> modes;
  uint64_t RequestAgentBrowser(const std::string& profile_id) override {
    ++requests;
    requested_profiles.push_back(profile_id);
    return refuse ? 0 : next_token++;
  }
  std::vector<ProfileInfo> Profiles() override { return profiles; }
  std::vector<std::string> DisallowedProfiles() override { return disallowed; }
  void CloseBrowser(int64_t window) override { closed.push_back(window); }
  int32_t TabOfTarget(const std::string& target_id) override {
    auto it = tabs.find(target_id);
    return it == tabs.end() ? -1 : it->second;
  }
  std::string JavaScriptDialogState(const std::string& target_id) override {
    state_asked.push_back(target_id);
    auto it = dialogs.find(target_id);
    return it == dialogs.end() ? R"({"found":false})" : it->second;
  }
  bool HandleJavaScriptDialog(const std::string& target_id,
                              bool accept,
                              const std::optional<std::string>& prompt_text,
                              bool* handled) override {
    handle_calls.push_back({target_id, accept, prompt_text});
    *handled = dialogs.count(target_id) && !handle_refuses &&
               dialogs[target_id].find("\"open\":true") != std::string::npos;
    return dialogs.count(target_id) && !handle_refuses;
  }
  struct HandleCall {
    std::string target;
    bool accept;
    std::optional<std::string> prompt_text;
  };
  std::map<std::string, std::string> dialogs;  // target -> framework JSON
  std::vector<std::string> state_asked;
  std::vector<HandleCall> handle_calls;
  bool handle_refuses = false;

  int requests = 0;
  std::vector<std::string> requested_profiles;
  // One loaded profile unless a test says otherwise.
  std::vector<ProfileInfo> profiles = {{"Default", "Person 1", true}};
  std::vector<std::string> disallowed;
  bool refuse = false;
  uint64_t next_token = 5000;
  std::vector<int64_t> closed;
  std::map<std::string, int32_t> tabs;
};

class RecordingObserver : public AgentTaskObserver {
 public:
  void OnAgentTasksChanged(const AgentTaskSnapshot& snapshot) override {
    snapshots.push_back(snapshot);
  }
  void OnAgentEvent(const std::string& owner,
                    const std::string& type,
                    const std::string& payload_json) override {
    events.push_back(owner + " " + type + " " + payload_json);
  }
  std::vector<std::string> events;
  std::vector<AgentTaskSnapshot> snapshots;
};

AgentPrincipal Principal(const char* capability, int protocol = 2) {
  AgentPrincipal principal;
  principal.protocol = protocol;
  principal.capability_id = capability;
  principal.capabilities = kAgentSpaceCapability;
  return principal;
}

class AgentSpacesTest : public IncognitoSpaceTest {
 protected:
  AgentSpacesTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
    tasks()->SetAgentTaskObserver(&observer_);
  }
  void TearDown() override {
    tasks()->SetAgentTaskObserver(nullptr);
    IncognitoSpaceTest::TearDown();
  }

  AgentTaskHost* tasks() { return controller_.agent_tasks(); }

  // A verb as the channel runs it on the UI thread; the reply, once it came.
  struct Answer {
    bool came = false;
    AgentVerbResult result;
  };
  Answer* Run(const char* type,
              const std::string& payload,
              const char* capability = kCapA) {
    answers_.push_back(std::make_unique<Answer>());
    Answer* answer = answers_.back().get();
    tasks()->RunAgentVerb(Principal(capability), type, payload,
                          [answer](const AgentVerbResult& result) {
                            EXPECT_FALSE(answer->came) << "replied twice";
                            answer->came = true;
                            answer->result = result;
                          });
    return answer;
  }
  static std::string Task(const char* id) {
    return std::string("{\"taskId\":\"") + id + "\"}";
  }
  // The Browser the last agent request asked for arrives as `window`.
  ShellId AgentArrives(int64_t window) {
    tabs_.windows[window] = OneTab(41);
    const ShellId shell = framework_.Create({.window = window,
                                             .token = browsers_.next_token - 1,
                                             .kind = WindowKind::kAgent});
    return shell;
  }
  static TabsSnapshot OneTab(int32_t id) {
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = id;
    tab.url = "file:///agent.html";
    tab.active = true;
    snapshot.items.push_back(tab);
    return snapshot;
  }
  // A task "t1" of kCapA running in Browser 300.
  void TaskRuns() {
    Run("agentSpace.create", Task("t1"));
    AgentArrives(300);
    host_.RunTasks();
  }
  ShellId SecondWindow(int64_t window) {
    const ShellId shell = framework_.ChromiumBrowser(window);
    host_.RunTasks();
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  // The clock moves on; the posted tasks (the 10 s tick among them) run.
  void Pass(int64_t ms) {
    now_ms_ += ms;
    host_.RunTasks();
  }
  // The Browser closes: its id is dead, then the client is told.
  void CloseBrowser(int64_t window) {
    host_.KillWindow(window);
    controller_.OnBrowserWindowClosing(window);
  }
  // The framework destroyed the shell (header rule 18).
  void DestroyShell(ShellId shell) {
    host_.Destroy(shell);
    controller_.OnShellClosed(shell);
  }
  void ExpectNoDeadIds() {
    EXPECT_EQ(0, host_.dead_id_calls);
    EXPECT_EQ(0, host_.dead_window_calls);
    EXPECT_EQ(0, host_.bad_instance_calls);
  }
  // The last tabs slice posted to `shell`'s page as compact JSON with
  // sorted keys, "" for none.
  std::string LastTabs(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::optional<base::Value> tabs =
          host_.posts[i].shell == shell
              ? StateSlice(host_.posts[i].json, "tabs")
              : std::nullopt;
      if (tabs) {
        return Canonical(*tabs);
      }
    }
    return "";
  }
  // The last scope the channel was told has no Browser (none told: none).
  bool ScopeIsEmpty() const {
    return observer_.snapshots.empty() ||
           observer_.snapshots.back().windows.empty();
  }
  bool Presented(int64_t window) const {
    for (const auto& present : host_.presents) {
      if (present.window == window) {
        return true;
      }
    }
    return false;
  }

  FakeAgentBrowsers browsers_;
  RecordingObserver observer_;
  int64_t now_ms_ = 10'000'000;
  std::vector<std::unique_ptr<Answer>> answers_;
};

// --- agentSpace.create ------------------------------------------------------

TEST_F(AgentSpacesTest, CreateIsAnsweredOnlyOnceItsBrowserCame) {
  Start();
  Answer* answer =
      Run("agentSpace.create", R"({"taskId":"t1","agentName":"Codex"})");
  EXPECT_EQ(1, browsers_.requests);
  EXPECT_FALSE(answer->came);
  AgentArrives(300);
  // Announced, but the Browser has no tab yet: answered from a task.
  EXPECT_FALSE(answer->came);
  host_.RunTasks();
  ASSERT_TRUE(answer->came);
  EXPECT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"ownership":"agent","spaceId":"agentspace-1","windowId":300})",
            answer->result.fields_json);
}

TEST_F(AgentSpacesTest, TheScopeIsPublishedBeforeTheAnswer) {
  Start();
  Answer* answer = Run("agentSpace.create", Task("t1"));
  AgentArrives(300);
  ASSERT_FALSE(observer_.snapshots.empty());
  EXPECT_EQ(std::vector<int64_t>{300},
            observer_.snapshots.back().windows[kCapA]);
  EXPECT_EQ(std::vector<std::string>{"t1"},
            observer_.snapshots.back().tasks[kCapA]);
  EXPECT_FALSE(answer->came);
  host_.RunTasks();
  EXPECT_TRUE(answer->came);
}

TEST_F(AgentSpacesTest, ARefusedRequestFailsAndLeavesNoTask) {
  Start();
  browsers_.refuse = true;
  Answer* answer = Run("agentSpace.create", Task("t1"));
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer->result.code);
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.code ==
              AgentErrorCode::kUnknownTask);
  EXPECT_NE(
      std::string::npos,
      Run("agentSpace.list", "{}")->result.fields_json.find(R"("tasks":[])"));
}

TEST_F(AgentSpacesTest, ABrowserThatNeverComesTimesOutAndIsClosedLate) {
  Start();
  Answer* answer = Run("agentSpace.create", Task("t1"));
  Pass(10'000);
  EXPECT_FALSE(answer->came) << "20 s is the limit (Windows kCreateTimeoutMs)";
  Pass(10'001);
  Pass(10'000);
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateTimeout, answer->result.code);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
  // It comes after all: held hidden, never shown, closed.
  AgentArrives(300);
  host_.RunTasks();
  EXPECT_FALSE(Presented(300));
  EXPECT_EQ(std::vector<int64_t>{300}, host_.forced_closes);
}

TEST_F(AgentSpacesTest, WithNoPhiWindowCreateFailsAndAsksForNothing) {
  // Nothing opened yet.
  Answer* answer = Run("agentSpace.create", Task("t1"));
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer->result.code);
  EXPECT_EQ(0, browsers_.requests);
}

TEST_F(AgentSpacesTest, BehindAShutGateCreateFailsAndAsksForNothing) {
  Start();
  gate_.open = false;
  Answer* answer = Run("agentSpace.create", Task("t1"));
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer->result.code);
  EXPECT_EQ(0, browsers_.requests);
}

TEST_F(AgentSpacesTest, ABrowserNoWindowCanTakeFailsItsTask) {
  Start();
  Answer* answer = Run("agentSpace.create", Task("t1"));
  gate_.open = false;  // Shut while the Browser was on its way.
  EXPECT_EQ(0u, AgentArrives(300));
  host_.RunTasks();
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer->result.code);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
}

TEST_F(AgentSpacesTest, ASecondCreateOfALiveTaskAnswersItAgain) {
  Start();
  TaskRuns();
  Answer* again = Run("agentSpace.create", Task("t1"));
  ASSERT_TRUE(again->came);
  EXPECT_EQ(R"({"ownership":"agent","spaceId":"agentspace-1","windowId":300})",
            again->result.fields_json);
  EXPECT_EQ(1, browsers_.requests);
}

TEST_F(AgentSpacesTest, ACreateWhileItsBrowserIsOnItsWayFails) {
  Start();
  Run("agentSpace.create", Task("t1"));
  Answer* again = Run("agentSpace.create", Task("t1"));
  ASSERT_TRUE(again->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, again->result.code);
  EXPECT_EQ(1, browsers_.requests);
}

TEST_F(AgentSpacesTest, NumbersAreTheLowestFree) {
  Start();
  TaskRuns();
  Run("agentSpace.create", Task("t2"));
  AgentArrives(301);
  host_.RunTasks();
  const std::string list = Run("agentSpace.list", "{}")->result.fields_json;
  EXPECT_NE(std::string::npos, list.find(R"("number":1)"));
  EXPECT_NE(std::string::npos, list.find(R"("number":2)"));
}

TEST_F(AgentSpacesTest, AnInvalidPayloadIsInvalid) {
  Start();
  for (const char* type :
       {"agentSpace.create", "agentSpace.complete", "agentSpace.ping"}) {
    Answer* answer = Run(type, R"({"taskId":5})");
    ASSERT_TRUE(answer->came) << type;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer->result.code) << type;
  }
}

// --- complete, list, ping, ownership ----------------------------------------

TEST_F(AgentSpacesTest, CompleteClosesTheBrowserAndEndsTheTask) {
  Start();
  TaskRuns();
  Answer* answer = Run("agentSpace.complete", Task("t1"));
  ASSERT_TRUE(answer->came);
  EXPECT_TRUE(answer->result.ok);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  EXPECT_TRUE(ScopeIsEmpty());
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})",
            Run("agentSpace.list", "{}")->result.fields_json);
  // Then the framework closes it.
  CloseBrowser(300);
  host_.RunTasks();
  ExpectNoDeadIds();
}

TEST_F(AgentSpacesTest, CompleteOfATaskOnItsWayFailsItsCreate) {
  Start();
  Answer* create = Run("agentSpace.create", Task("t1"));
  EXPECT_TRUE(Run("agentSpace.complete", Task("t1"))->result.ok);
  ASSERT_TRUE(create->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, create->result.code);
  AgentArrives(300);
  host_.RunTasks();
  EXPECT_FALSE(Presented(300));
  EXPECT_EQ(std::vector<int64_t>{300}, host_.forced_closes);
}

TEST_F(AgentSpacesTest, TheListHasTheCallersTasks) {
  Start();
  TaskRuns();
  const std::string list = Run("agentSpace.list", "{}")->result.fields_json;
  EXPECT_NE(std::string::npos, list.find(R"("taskId":"t1")"));
  EXPECT_NE(std::string::npos, list.find(R"("windowId":300)"));
  EXPECT_NE(std::string::npos, list.find(R"("keepAliveRemainingSeconds":120)"));
}

TEST_F(AgentSpacesTest, PingAnswersForALiveTaskOnly) {
  Start();
  TaskRuns();
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.ok);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("nope"))->result.code);
}

// Mac AgentSpaceRouter.swift:52-57: another driver's task is as unknown as
// one that does not exist.
TEST_F(AgentSpacesTest, AnotherCapabilitysTaskLooksUnknown) {
  Start();
  TaskRuns();
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"), kCapB)->result.code);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.complete", Task("t1"), kCapB)->result.code);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})",
            Run("agentSpace.list", "{}", kCapB)->result.fields_json);
  EXPECT_EQ(AgentErrorCode::kCreateFailed,
            Run("agentSpace.create", Task("t1"), kCapB)->result.code);
  EXPECT_TRUE(browsers_.closed.empty());
}

// A connection that drops keeps its tasks: they are its capability's, and
// the next connection with it (another wire, too) finds them.
TEST_F(AgentSpacesTest, TheNextConnectionOfTheCapabilityFindsItsTasks) {
  Start();
  TaskRuns();
  answers_.push_back(std::make_unique<Answer>());
  Answer* answer = answers_.back().get();
  tasks()->RunAgentVerb(Principal(kCapA, 1), "agentSpace.list", "{}",
                        [answer](const AgentVerbResult& result) {
                          answer->came = true;
                          answer->result = result;
                        });
  ASSERT_TRUE(answer->came);
  EXPECT_NE(std::string::npos,
            answer->result.fields_json.find(R"("taskId":"t1")"));
}

// --- A task nobody tends ----------------------------------------------------

TEST_F(AgentSpacesTest, ATaskSilentFor120SecondsIsClosed) {
  Start();
  TaskRuns();
  Pass(110'000);
  EXPECT_TRUE(browsers_.closed.empty());
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
  EXPECT_TRUE(ScopeIsEmpty());
}

TEST_F(AgentSpacesTest, APingKeepsItAlive) {
  Start();
  TaskRuns();
  Pass(100'000);
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.ok);
  Pass(60'000);
  Pass(10'000);
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_TRUE(
      Run("agentSpace.ping", R"({"taskId":"t1","ttlSeconds":600})")->result.ok);
  for (int i = 0; i < 50; ++i) {
    Pass(10'000);
  }
  EXPECT_TRUE(browsers_.closed.empty()) << "600 s bought";
  for (int i = 0; i < 12; ++i) {
    Pass(10'000);
  }
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// --- Where the Browser lives ------------------------------------------------

TEST_F(AgentSpacesTest, ItIsAHiddenInstanceOfTheWindowUsedLast) {
  Start();
  const ShellId second = SecondWindow(200);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  const std::string spaces = LastSpaces(first_);
  const std::string tabs = LastTabs(first_);
  const size_t shows = host_.shows.size();
  const size_t presents = host_.presents.size();
  Run("agentSpace.create", Task("t1"));
  EXPECT_EQ(first_, AgentArrives(300));
  host_.RunTasks();
  EXPECT_EQ(first_, host_.attached[300]);
  EXPECT_FALSE(Presented(300));
  EXPECT_EQ(presents, host_.presents.size()) << "nothing presented";
  EXPECT_EQ(shows, host_.shows.size()) << "no window shown or raised";
  EXPECT_EQ(100, PresentedIn(first_));
  EXPECT_EQ(200, PresentedIn(second));
  // The strip gains the task's pip at its end and nothing else.
  const std::optional<base::DictValue> before =
      base::JSONReader::ReadDict(spaces, base::JSON_PARSE_RFC);
  const std::optional<base::Value> after = LastSpacesSlice(first_);
  if (!before || !after || !after->is_dict()) {
    FAIL() << "the strip's items are missing";
  }
  const base::ListValue* items_before = before->FindList("items");
  const base::ListValue* items_after = after->GetDict().FindList("items");
  ASSERT_TRUE(items_before && items_after);
  ASSERT_EQ(items_before->size() + 1, items_after->size());
  for (size_t i = 0; i < items_before->size(); ++i) {
    EXPECT_TRUE((*items_before)[i] == (*items_after)[i])
        << "the strip is as it was: " << i;
  }
  EXPECT_EQ("agentspace-1", SpaceIds(first_).back()) << "with the pip after";
  EXPECT_EQ(tabs, LastTabs(first_)) << "the tab list is as it was";
  EXPECT_FALSE(tabs.empty());
  EXPECT_EQ("default-space", CurrentOf(first_));
  ExpectNoDeadIds();
}

// It is no instance the window may fall back to: a vetoed close that took
// the presented Browser shows another of the window's own, never it (shell
// header rule 19; OnShellCloseCancelled shows the lowest instance left).
TEST_F(AgentSpacesTest, AVetoedCloseNeverPresentsIt) {
  Start();
  TaskRuns();
  controller_.OnShellCloseRequested(first_);
  CloseBrowser(100);
  controller_.OnShellCloseCancelled(first_);
  host_.RunTasks();
  EXPECT_FALSE(Presented(300));
}

TEST_F(AgentSpacesTest, TheOtherWindowWhenItWasUsedLast) {
  Start();
  const ShellId second = SecondWindow(200);
  controller_.OnShellActivated(second);
  host_.RunTasks();
  Run("agentSpace.create", Task("t1"));
  EXPECT_EQ(second, AgentArrives(300));
}

TEST_F(AgentSpacesTest, NeverAStandaloneIncognitoWindow) {
  Start();
  const ShellId incognito = framework_.IncognitoBrowser(250);
  host_.RunTasks();
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  Run("agentSpace.create", Task("t1"));
  EXPECT_EQ(first_, AgentArrives(300));
}

TEST_F(AgentSpacesTest, ItsPageAskingForAttentionSwitchesAndRaisesNothing) {
  Start();
  TaskRuns();
  const size_t shows = host_.shows.size();
  const std::string current = CurrentOf(first_);
  bool handled = false;
  controller_.OnHostedWindowShow(300, /*activate=*/true, &handled);
  host_.RunTasks();
  EXPECT_FALSE(handled);
  EXPECT_EQ(shows, host_.shows.size());
  EXPECT_EQ(current, CurrentOf(first_));
  EXPECT_FALSE(Presented(300));
}

TEST_F(AgentSpacesTest, SwitchingSpacesNeverPresentsIt) {
  Start();
  TaskRuns();
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2: its first visit asks for one.
  Arrives(400);
  Key(first_, 400, kVk1, kCtrl);  // Back to the default Space.
  EXPECT_EQ(100, PresentedIn(first_));
  EXPECT_FALSE(Presented(300));
  EXPECT_EQ(std::string::npos, LastSpaces(first_).find("300"));
}

TEST_F(AgentSpacesTest, ClosingAnIncognitoSpaceLeavesIt) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  TaskRuns();
  // The Incognito Space's Browser goes (its last tab closed by the page).
  CloseBrowser(200);
  host_.RunTasks();
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_TRUE(std::find(host_.forced_closes.begin(), host_.forced_closes.end(),
                        300) == host_.forced_closes.end());
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.ok);
}

// Deleting the Space the window shows closes that Space's Browsers, not
// the agent's (it is in no Space).
TEST_F(AgentSpacesTest, DeletingASpaceLeavesIt) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2.
  Arrives(150);
  TaskRuns();
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  const std::string open = port_.posts.back().json;
  const std::string id = std::to_string(OverlayId(open));
  controller_.OnOverlayMessage(
      first_,
      ("{\"v\":1,\"type\":\"button\",\"id\":" + id + ",\"button\":\"delete\"}")
          .c_str());
  host_.RunTasks();
  EXPECT_NE(CurrentOf(first_), "s2") << "the Space was deleted";
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_TRUE(std::find(host_.forced_closes.begin(), host_.forced_closes.end(),
                        300) == host_.forced_closes.end());
  EXPECT_FALSE(Presented(300));
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.ok);
}

TEST_F(AgentSpacesTest, ItsBrowserClosingByItselfEndsTheTask) {
  Start();
  TaskRuns();
  CloseBrowser(300);
  host_.RunTasks();
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
  EXPECT_TRUE(ScopeIsEmpty());
  EXPECT_TRUE(browsers_.closed.empty()) << "it is gone already";
  EXPECT_EQ(100, PresentedIn(first_));
  ExpectNoDeadIds();
}

TEST_F(AgentSpacesTest, ItsHostWindowClosingEndsTheTask) {
  Start();
  TaskRuns();
  // The user's close of the window: the framework closes its instances,
  // the hidden one among them (shell header rules 16, 17), then the shell.
  CloseBrowser(300);
  CloseBrowser(100);
  DestroyShell(first_);
  host_.RunTasks();
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.ping", Task("t1"))->result.code);
  EXPECT_TRUE(ScopeIsEmpty());
}

TEST_F(AgentSpacesTest, AnAgentBrowserNobodyAskedForIsNotTaken) {
  Start();
  // A kAgent Browser with a token the agent tasks never handed out.
  framework_.Create({.window = 300, .token = 77, .kind = WindowKind::kAgent});
  host_.RunTasks();
  EXPECT_FALSE(Presented(300));
  EXPECT_TRUE(ScopeIsEmpty());
}

// --- What the agent sees ----------------------------------------------------

TEST_F(AgentSpacesTest, OnlyThePagesOfTheCapabilitysTasksAreVisible) {
  Start();
  TaskRuns();
  browsers_.tabs = {{"agent-page", 41}, {"user-page", 1}};
  const std::vector<bool> visible =
      tasks()->AgentTargetsVisible(kCapA, {{"agent-page", "page"},
                                           {"agent-page", ""},
                                           {"user-page", "page"},
                                           {"unknown", "page"},
                                           {"agent-page", "service_worker"}});
  EXPECT_EQ((std::vector<bool>{true, true, false, false, false}), visible);
  EXPECT_EQ((std::vector<bool>{false}),
            tasks()->AgentTargetsVisible(kCapB, {{"agent-page", "page"}}));
}

TEST_F(AgentSpacesTest, WithoutATaskNothingIsVisible) {
  Start();
  browsers_.tabs = {{"user-page", 1}};
  EXPECT_EQ((std::vector<bool>{false}),
            tasks()->AgentTargetsVisible(kCapA, {{"user-page", "page"}}));
}

// agentSpace.resolveTabIds (Mac framework phi_protocol.pdl:17-26,
// Windows phi_verbs_lifecycle.cc:877-892): one integer per input, in order,
// without a task. A target the caller may not see (another capability's
// page, the user's, an unknown one) is -1 and the request does not fail.
TEST_F(AgentSpacesTest, ResolveTabIdsAnswersTheCallersPagesAndMinusOneElse) {
  Start();
  TaskRuns();
  browsers_.tabs = {{"agent-page", 41}, {"user-page", 1}};
  Answer* answer =
      Run("agentSpace.resolveTabIds",
          R"({"targetIds":["user-page","agent-page","unknown","agent-page"]})");
  ASSERT_TRUE(answer->came);
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"tabIds":[-1,41,-1,41]})", answer->result.fields_json);
  Answer* other =
      Run("agentSpace.resolveTabIds", R"({"targetIds":["agent-page"]})", kCapB);
  ASSERT_TRUE(other->result.ok);
  EXPECT_EQ(R"({"tabIds":[-1]})", other->result.fields_json);
  // Another capability with a task of its own: its page, not the first one's.
  Run("agentSpace.create", Task("t2"), kCapB);
  AgentArrives(301);
  tabs_.windows[301] = OneTab(42);
  host_.RunTasks();
  browsers_.tabs["other-page"] = 42;
  Answer* neighbour =
      Run("agentSpace.resolveTabIds",
          R"({"targetIds":["agent-page","other-page"]})", kCapB);
  ASSERT_TRUE(neighbour->result.ok);
  EXPECT_EQ(R"({"tabIds":[-1,42]})", neighbour->result.fields_json);
  Answer* none = Run("agentSpace.resolveTabIds", R"({"targetIds":[]})");
  ASSERT_TRUE(none->result.ok);
  EXPECT_EQ(R"({"tabIds":[]})", none->result.fields_json);
}

// targetIds missing or not an array of strings is invalid_payload.
TEST_F(AgentSpacesTest, ResolveTabIdsRefusesAPayloadWithoutTargetIdStrings) {
  Start();
  TaskRuns();
  for (const char* payload :
       {"{}", R"({"targetIds":"agent-page"})", R"({"targetIds":[1]})",
        R"({"targetIds":["agent-page",null]})"}) {
    Answer* answer = Run("agentSpace.resolveTabIds", payload);
    ASSERT_TRUE(answer->came) << payload;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer->result.code) << payload;
    EXPECT_FALSE(answer->result.ok) << payload;
  }
}

// It names no task and keeps none alive (Mac's command is no
// message of a task).
TEST_F(AgentSpacesTest, ResolveTabIdsKeepsNoTaskAlive) {
  Start();
  TaskRuns();
  browsers_.tabs = {{"agent-page", 41}};
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  ASSERT_TRUE(Run("agentSpace.resolveTabIds", R"({"targetIds":["agent-page"]})")
                  ->result.ok);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// --- The verbs of an ordinary round -----------------------------------------

// The model behind the controller's task host, as it stands.
const AgentTask* Model(AgentTaskHost* host, const char* task_id) {
  return static_cast<AgentSpacesUi*>(host)->tasks().Find(task_id);
}

// Mac AgentSpaceRouter.swift:532-547: the caller's live task is the agent's;
// another
// driver's task and an unknown one answer "none", never unknown_task; no
// taskId is invalid_payload (Mac; Windows answers none, Mac wins).
TEST_F(AgentSpacesTest, GetOwnershipAnswersTheCallersTaskOnly) {
  Start();
  TaskRuns();
  Answer* mine = Run("agentSpace.getOwnership", Task("t1"));
  ASSERT_TRUE(mine->came);
  ASSERT_TRUE(mine->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"agent"})", mine->result.fields_json));
  Answer* other = Run("agentSpace.getOwnership", Task("t1"), kCapB);
  ASSERT_TRUE(other->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"none"})", other->result.fields_json));
  Answer* unknown = Run("agentSpace.getOwnership", Task("nope"));
  ASSERT_TRUE(unknown->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"none"})", unknown->result.fields_json));
  EXPECT_EQ(AgentErrorCode::kInvalidPayload,
            Run("agentSpace.getOwnership", "{}")->result.code);
  EXPECT_EQ(AgentErrorCode::kInvalidPayload,
            Run("agentSpace.getOwnership", R"({"taskId":7})")->result.code);
}

// Mac AgentSpaceRouter.swift:310-329: caption and state are independent;
// what they set is what agentSpace.list shows (the caption and status
// fields Mac's and Windows's list have, R/:240-298,
// phi_agent_spaces.cc:206-234).
TEST_F(AgentSpacesTest, SetStateIsWhatTheListShows) {
  Start();
  TaskRuns();
  EXPECT_TRUE(Run("agentSpace.setState",
                  R"({"taskId":"t1","caption":"Reading the page"})")
                  ->result.ok);
  EXPECT_TRUE(Run("agentSpace.setState", R"({"taskId":"t1","state":"idle"})")
                  ->result.ok);
  const std::string list = Run("agentSpace.list", "{}")->result.fields_json;
  EXPECT_NE(std::string::npos, list.find(R"("caption":"Reading the page")"));
  EXPECT_NE(std::string::npos, list.find(R"("status":"idle")"));
}

// Mac AgentSpaceRouter.swift:474-483: the task fails; the message defaults
// to "error"; list shows "failed" (neither Mac's nor Windows's list has a
// field for the message).
TEST_F(AgentSpacesTest, MarkErrorIsWhatTheListShows) {
  Start();
  TaskRuns();
  EXPECT_TRUE(Run("agentSpace.markError",
                  R"({"taskId":"t1","message":"no such button"})")
                  ->result.ok);
  EXPECT_EQ("no such button", Model(tasks(), "t1")->error_message);
  // The skill reports idle at every round's end; the failure stays.
  Run("agentSpace.setState", R"({"taskId":"t1","state":"idle"})");
  EXPECT_NE(std::string::npos,
            Run("agentSpace.list", "{}")
                ->result.fields_json.find(R"("status":"failed")"));
  EXPECT_TRUE(Run("agentSpace.markError", Task("t1"))->result.ok);
  EXPECT_EQ("error", Model(tasks(), "t1")->error_message);
}

// Every task verb here: another capability's task and an unknown
// one are unknown_task (Mac callerMayControl, R/:52-83), and nothing of the
// task changes; no taskId is invalid_payload.
TEST_F(AgentSpacesTest, TheTaskVerbsReachOnlyTheCallersTask) {
  Start();
  TaskRuns();
  const char* const kVerbsOfATask[] = {
      "agentSpace.setState", "agentSpace.markError",
      "agentSpace.readUserMessages", "agentSpace.panelSize"};
  for (const char* verb : kVerbsOfATask) {
    SCOPED_TRACE(verb);
    EXPECT_EQ(
        AgentErrorCode::kUnknownTask,
        Run(verb, R"({"taskId":"t1","caption":"x","state":"idle"})", kCapB)
            ->result.code);
    EXPECT_EQ(AgentErrorCode::kUnknownTask,
              Run(verb, Task("nope"))->result.code);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, Run(verb, "{}")->result.code);
  }
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.log", R"({"taskId":"t1","text":"hi"})", kCapB)
                ->result.code);
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Run("agentSpace.openTab",
                R"({"taskId":"t1","url":"file:///page.html"})", kCapB)
                ->result.code);
  const AgentTask* task = Model(tasks(), "t1");
  EXPECT_EQ("running", task->status);
  EXPECT_EQ("", task->caption);
  EXPECT_EQ("", task->error_message);
  for (const std::string& call : tabs_.calls) {
    EXPECT_EQ(std::string::npos, call.find("open")) << call;
  }
}

// Mac callerMayControl (AgentSpaceRouter.swift:59-64): every control
// message of the caller's task refreshes its 120 s keep-alive, not only
// ping.
TEST_F(AgentSpacesTest, ATaskThatOnlyGetsSetStateStaysAlive) {
  Start();
  TaskRuns();
  for (int round = 0; round < 3; ++round) {
    for (int i = 0; i < 10; ++i) {
      Pass(10'000);
    }
    ASSERT_TRUE(
        Run("agentSpace.setState", R"({"taskId":"t1","caption":"working"})")
            ->result.ok);
  }
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_TRUE(browsers_.closed.empty()) << "330 s, a message every 100 s";
  EXPECT_NE(nullptr, Model(tasks(), "t1"));
}

// Another capability's messages keep nothing of the task alive.
TEST_F(AgentSpacesTest, AnotherCapabilitysMessagesKeepNothingAlive) {
  Start();
  TaskRuns();
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  Run("agentSpace.setState", R"({"taskId":"t1","state":"running"})", kCapB);
  Run("agentSpace.log", R"({"taskId":"t1","text":"hi"})", kCapB);
  Run("agentSpace.getOwnership", Task("t1"), kCapB);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac handleCursor / handleEffect (AgentSpaceRouter.swift:331-372; Windows
// kAgentCursor, kAgentEffect, phi_verb_registry.cc:577-590): the payload
// first (invalid_payload), then the caller's own task (unknown_task), ok
// otherwise.
TEST_F(AgentSpacesTest, TheCursorAndEffectVerbsCheckTheirPayloadThenTheTask) {
  Start();
  TaskRuns();
  const struct {
    const char* type;
    const char* payload;
    bool ok;
    AgentErrorCode code;
  } cases[] = {
      {"agentSpace.cursor", R"({"taskId":"t1","x":10,"y":20})", true, {}},
      {"agentSpace.cursor",
       R"({"taskId":"t1","x":10,"y":20,"tabId":0})",
       true,
       {}},
      {"agentSpace.cursor", R"({"taskId":"t1","x":10})", false,
       AgentErrorCode::kInvalidPayload},
      {"agentSpace.cursor", R"({"taskId":"t1","x":"1","y":2})", false,
       AgentErrorCode::kInvalidPayload},
      {"agentSpace.cursor", R"({"x":1,"y":2})", false,
       AgentErrorCode::kInvalidPayload},
      {"agentSpace.cursor", R"({"taskId":"nope","x":1,"y":2})", false,
       AgentErrorCode::kUnknownTask},
      {"agentSpace.effect", R"({"taskId":"t1","kind":"click"})", true, {}},
      {"agentSpace.effect",
       R"({"taskId":"t1","kind":"scroll","dy":-3})",
       true,
       {}},
      {"agentSpace.effect", R"({"taskId":"t1","kind":"swipe"})", false,
       AgentErrorCode::kInvalidPayload},
      {"agentSpace.effect", R"({"taskId":"t1"})", false,
       AgentErrorCode::kInvalidPayload},
      {"agentSpace.effect", R"({"taskId":"nope","kind":"click"})", false,
       AgentErrorCode::kUnknownTask},
  };
  for (const auto& c : cases) {
    const Answer* answer = Run(c.type, c.payload);
    ASSERT_TRUE(answer->came) << c.payload;
    EXPECT_EQ(c.ok, answer->result.ok) << c.type << " " << c.payload;
    if (!c.ok) {
      EXPECT_EQ(c.code, answer->result.code) << c.type << " " << c.payload;
    }
  }
  // The last good point is the task's (Mac cursorBySpaceId, :1377); the
  // refused ones changed nothing.
  EXPECT_EQ(std::make_optional(std::make_pair(10.0, 20.0)),
            Model(tasks(), "t1")->cursor);
}

TEST_F(AgentSpacesTest, AnotherCapabilitysTaskHasNoCursorOrEffect) {
  Start();
  TaskRuns();
  for (const char* verb : {"agentSpace.cursor", "agentSpace.effect"}) {
    const Answer* answer =
        Run(verb, R"({"taskId":"t1","x":1,"y":2,"kind":"click"})", kCapB);
    ASSERT_TRUE(answer->came);
    EXPECT_FALSE(answer->result.ok);
    EXPECT_EQ(AgentErrorCode::kUnknownTask, answer->result.code);
  }
  EXPECT_FALSE(Model(tasks(), "t1")->cursor.has_value());
}

// Mac callerMayControl (AgentSpaceRouter.swift:66-84) touches the keep-alive
// by default and neither handler turns it off: a driver that only moves its
// cursor stays alive; another capability's does not.
TEST_F(AgentSpacesTest, TheCursorAndEffectKeepTheTaskAlive) {
  Start();
  TaskRuns();
  for (int round = 0; round < 3; ++round) {
    for (int i = 0; i < 10; ++i) {
      Pass(10'000);
    }
    ASSERT_TRUE(Run(round == 1 ? "agentSpace.effect" : "agentSpace.cursor",
                    R"({"taskId":"t1","x":1,"y":2,"kind":"click"})")
                    ->result.ok);
  }
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_TRUE(browsers_.closed.empty()) << "330 s, a message every 100 s";
  EXPECT_NE(nullptr, Model(tasks(), "t1"));
}

TEST_F(AgentSpacesTest, ANeighboursCursorKeepsNothingAlive) {
  Start();
  TaskRuns();
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  Run("agentSpace.cursor", R"({"taskId":"t1","x":1,"y":2})", kCapB);
  Run("agentSpace.effect", R"({"taskId":"t1","kind":"click"})", kCapB);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Linux has no console the user types into: always no message
// (Mac AgentSpaceRouter.swift:454-472 drains its console's queue).
TEST_F(AgentSpacesTest, ReadUserMessagesIsAlwaysEmpty) {
  Start();
  TaskRuns();
  Answer* answer = Run("agentSpace.readUserMessages", Task("t1"));
  ASSERT_TRUE(answer->result.ok);
  EXPECT_TRUE(JsonEq(R"({"messages":[]})", answer->result.fields_json));
}

// Windows phi_verbs_lifecycle.cc:413-467 (no transcript, as
// Windows): one line or `entries`, checked and dropped; nothing with text
// is invalid_payload; more than 200 entries are accepted, the first 200
// looked at.
TEST_F(AgentSpacesTest, LogChecksItsLinesAndDropsThem) {
  Start();
  TaskRuns();
  EXPECT_TRUE(Run("agentSpace.log",
                  R"({"taskId":"t1","kind":"action","text":"goto page"})")
                  ->result.ok);
  EXPECT_TRUE(Run("agentSpace.log", R"({"taskId":"t1","entries":[{"text":" "},)"
                                    R"({"text":"a","kind":"assistant"}]})")
                  ->result.ok);
  EXPECT_TRUE(
      Run("agentSpace.log", R"({"taskId":"t1","text":" ","detail":"why"})")
          ->result.ok);
  EXPECT_TRUE(Run("agentSpace.log",
                  R"({"taskId":"t1","entries":[{"kind":"activity",)"
                  R"("agent":"Claude","text":""}]})")
                  ->result.ok);
  std::string many = R"({"taskId":"t1","entries":[)";
  for (int i = 0; i < 201; ++i) {
    many += std::string(i ? "," : "") + R"({"text":"line"})";
  }
  many += "]}";
  EXPECT_TRUE(Run("agentSpace.log", many)->result.ok);
  // Only the 201st has text: not looked at.
  std::string late = R"({"taskId":"t1","entries":[)";
  for (int i = 0; i < 200; ++i) {
    late += R"({"text":""},)";
  }
  late += R"({"text":"late"}]})";
  const char* const kNoLine[] = {
      R"({"taskId":"t1"})",
      R"({"taskId":"t1","text":"  \n"})",
      R"({"taskId":"t1","text":7})",
      R"({"taskId":"t1","entries":[]})",
      R"({"taskId":"t1","entries":[{"text":""},3]})",
      R"({"taskId":"t1","entries":[{"kind":"activity","agent":"pi"}]})",
      R"({"taskId":"t1","entries":[{"text":""}],"text":"top"})",
  };
  for (const char* payload : kNoLine) {
    SCOPED_TRACE(payload);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload,
              Run("agentSpace.log", payload)->result.code);
  }
  EXPECT_EQ(AgentErrorCode::kInvalidPayload,
            Run("agentSpace.log", late)->result.code);
  EXPECT_EQ(
      AgentErrorCode::kUnknownTask,
      Run("agentSpace.log", R"({"taskId":"nope","text":"x"})")->result.code);
}

// Mac AgentSpaceRouter.swift:390-392 (Windows :462-465): touch:false checks
// the owner but keeps the clock as it is.
TEST_F(AgentSpacesTest, LogKeepsItAliveUnlessTouchIsFalse) {
  Start();
  TaskRuns();
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  ASSERT_TRUE(
      Run("agentSpace.log", R"({"taskId":"t1","text":"x","touch":false})")
          ->result.ok);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac callerMayControl (AgentSpaceRouter.swift:59-64, :392: touch defaults
// to true); Windows :462-465.
TEST_F(AgentSpacesTest, LogKeepsItAlive) {
  Start();
  TaskRuns();
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  ASSERT_TRUE(
      Run("agentSpace.log", R"({"taskId":"t1","text":"x"})")->result.ok);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_TRUE(browsers_.closed.empty());
}

// Mac AgentSpaceRouter.swift:579-598: a BACKGROUND tab in the task's own
// Browser (focusAfterCreate: false, TabsProxy::NewTabWithUrlBackground):
// the framework interface opens a foreground one (OpenTab), so the tab
// that was active is selected again (a Linux choice). Nothing of the
// user's window changes. No scheme is refused (Windows passes the URL to
// the framework, phi_verbs_lifecycle.cc:512-521).
TEST_F(AgentSpacesTest, OpenTabOpensABackgroundTabInTheTasksBrowserOnly) {
  Start();
  TaskRuns();
  const std::string spaces = LastSpaces(first_);
  const std::string tabs = LastTabs(first_);
  const size_t shows = host_.shows.size();
  const size_t presents = host_.presents.size();
  tabs_.calls.clear();
  Answer* answer =
      Run("agentSpace.openTab", R"({"taskId":"t1","url":"file:///page.html"})");
  ASSERT_TRUE(answer->came);
  EXPECT_TRUE(answer->result.ok);
  std::vector<std::string> opens;
  for (const std::string& call : tabs_.calls) {
    if (call.rfind("open ", 0) == 0 || call.rfind("activate ", 0) == 0) {
      opens.push_back(call);
    }
  }
  EXPECT_EQ((std::vector<std::string>{"open 300 file:///page.html",
                                      "activate 300 41"}),
            opens);
  host_.RunTasks();
  EXPECT_EQ(presents, host_.presents.size()) << "nothing presented";
  EXPECT_EQ(shows, host_.shows.size()) << "no window shown or raised";
  EXPECT_EQ(100, PresentedIn(first_));
  EXPECT_EQ(spaces, LastSpaces(first_)) << "the strip is as it was";
  EXPECT_EQ(tabs, LastTabs(first_)) << "the tab list is as it was";
  ExpectNoDeadIds();
}

TEST_F(AgentSpacesTest, OpenTabNeedsAUrlAndTheTasksBrowser) {
  Start();
  // Mac :581-583: no url, or an empty one, is invalid_payload.
  Run("agentSpace.create", Task("t1"));
  for (const char* payload :
       {R"({"taskId":"t1"})", R"({"taskId":"t1","url":""})",
        R"({"taskId":"t1","url":3})"}) {
    SCOPED_TRACE(payload);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload,
              Run("agentSpace.openTab", payload)->result.code);
  }
  // Mac :588-590: a task whose Browser has not come yet.
  EXPECT_EQ(
      AgentErrorCode::kUnknownTask,
      Run("agentSpace.openTab", R"({"taskId":"t1","url":"file:///page.html"})")
          ->result.code);
  AgentArrives(300);
  host_.RunTasks();
  // A tab the framework did not open (internal, a Linux choice).
  tabs_.actions_succeed = false;
  EXPECT_EQ(
      AgentErrorCode::kInternal,
      Run("agentSpace.openTab", R"({"taskId":"t1","url":"file:///page.html"})")
          ->result.code);
}

// Windows phi_verbs_lifecycle.cc:554-620 (the task's page area, in CSS
// pixels); a Linux instance follows its shell's content rectangle
// (phi_linux_shell_api.h rule 14), so the hidden Browser's page renders at
// the host window's content area: that is the answer, and it follows the
// host window (Choice: Windows answers a hidden Space with the size it
// held). Mac answers {width,height} (AgentSpaceRouter.swift:
// 529).
TEST_F(AgentSpacesTest, PanelSizeIsTheHostWindowsContentArea) {
  Start();
  TaskRuns();
  controller_.OnShellPageMessage(
      first_,
      R"({"v":1,"type":"content_rect","x":240,"y":3,"width":1040,"height":860})");
  Answer* answer = Run("agentSpace.panelSize", Task("t1"));
  ASSERT_TRUE(answer->result.ok);
  EXPECT_TRUE(
      JsonEq(R"({"width":1040,"height":860})", answer->result.fields_json));
  controller_.OnShellPageMessage(
      first_,
      R"({"v":1,"type":"content_rect","x":0,"y":3,"width":1280,"height":860})");
  EXPECT_TRUE(
      JsonEq(R"({"width":1280,"height":860})",
             Run("agentSpace.panelSize", Task("t1"))->result.fields_json));
}

// Windows :605-607: nothing measured yet is no_visible_panel, which the
// closed table names internal (the reason in the details, Windows
// phi_verb_registry.cc:302-316).
TEST_F(AgentSpacesTest, PanelSizeBeforeAnyLayoutIsNoVisiblePanel) {
  Start();
  TaskRuns();
  Answer* answer = Run("agentSpace.panelSize", Task("t1"));
  EXPECT_FALSE(answer->result.ok);
  EXPECT_EQ(AgentErrorCode::kInternal, answer->result.code);
  EXPECT_EQ(R"({"reason":"no_visible_panel"})", answer->result.fields_json);
}

// Mac's panelSize is no control message (it does not pass callerMayControl,
// AgentSpaceRouter.swift:514-531): the skill asks it every second, and it
// keeps nothing alive.
TEST_F(AgentSpacesTest, PanelSizeKeepsNothingAlive) {
  Start();
  TaskRuns();
  controller_.OnShellPageMessage(
      first_,
      R"({"v":1,"type":"content_rect","x":240,"y":3,"width":1040,"height":860})");
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  ASSERT_TRUE(Run("agentSpace.panelSize", Task("t1"))->result.ok);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// --- Profiles, persistent tasks, the agent's name ---------------------------

// Settings > Developer > "Profiles agents can use" with three profiles:
// Default (loaded), Work (cold), Home (loaded).
class AgentProfilesTest : public AgentSpacesTest {
 protected:
  AgentProfilesTest() {
    browsers_.profiles = {{"Default", "Person 1", true},
                          {"Profile 1", "Work", false},
                          {"Profile 2", "Home", true}};
  }
  // The refusal of a switched-off profile: Windows's reason, which the
  // closed table names internal (phi_verb_registry.cc:170-185, :302-316;
  // the skill reads details.reason, cdp.mjs #flatten).
  static void ExpectNotAllowed(const Answer* answer) {
    ASSERT_TRUE(answer->came);
    EXPECT_FALSE(answer->result.ok);
    EXPECT_EQ(AgentErrorCode::kInternal, answer->result.code);
    EXPECT_TRUE(JsonEq(R"({"reason":"profile_not_agent_allowed"})",
                       answer->result.fields_json));
  }
  // A task `id` of `capability` whose Browser came as `window`.
  void Runs(const std::string& payload,
            int64_t window,
            const char* capability = kCapA) {
    Answer* answer = Run("agentSpace.create", payload, capability);
    AgentArrives(window);
    host_.RunTasks();
    ASSERT_TRUE(answer->came);
    ASSERT_TRUE(answer->result.ok) << answer->result.fields_json;
  }
  std::string List(const char* capability = kCapA) {
    return Run("agentSpace.list", "{}", capability)->result.fields_json;
  }
};

// Windows ResolveAgentProfile (phi_verbs_lifecycle.cc:68-95): no profile
// named, the first one agents may use, a loaded one first. (Mac takes the
// first allowed whether loaded or not, AgentSpaceManager.swift:567-574;
// Linux follows Windows.)
TEST_F(AgentProfilesTest, WithoutAProfileTheFirstAllowedLoadedOneIsUsed) {
  Start();
  browsers_.disallowed = {"Default"};
  Run("agentSpace.create", Task("t1"));
  ASSERT_EQ(1u, browsers_.requested_profiles.size());
  EXPECT_EQ("Profile 2", browsers_.requested_profiles[0]);
}

TEST_F(AgentProfilesTest, WithNoAllowedProfileLoadedTheFirstAllowedIsUsed) {
  Start();
  browsers_.disallowed = {"Default", "Profile 2"};
  Run("agentSpace.create", R"({"taskId":"t1","profileId":""})");
  ASSERT_EQ(1u, browsers_.requested_profiles.size());
  EXPECT_EQ("Profile 1", browsers_.requested_profiles[0]);
}

// Mac resolveAgentCreateProfile (AgentSpaceManager.swift:577-579): by id,
// then by display name; profileName is the same field (Windows
// phi_verb_registry.cc:523).
TEST_F(AgentProfilesTest, ANamedProfileIsAskedForByIdOrName) {
  Start();
  Runs(R"({"taskId":"t1","profileId":"Profile 1"})", 300);
  Runs(R"({"taskId":"t2","profileName":"Home"})", 301);
  Run("agentSpace.create", R"({"taskId":"t3","profileId":"Work"})");
  EXPECT_EQ((std::vector<std::string>{"Profile 1", "Profile 2", "Profile 1"}),
            browsers_.requested_profiles);
}

// Mac AgentSpaceRouter.swift:186-189, Windows phi_verbs_lifecycle.cc:
// 263-269: nothing is made.
TEST_F(AgentProfilesTest, ANamedProfileSwitchedOffIsRefused) {
  Start();
  browsers_.disallowed = {"Profile 2"};
  ExpectNotAllowed(
      Run("agentSpace.create", R"({"taskId":"t1","profileId":"Profile 2"})"));
  ExpectNotAllowed(
      Run("agentSpace.create", R"({"taskId":"t1","profileName":"Home"})"));
  EXPECT_EQ(0, browsers_.requests);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})", List());
  EXPECT_TRUE(ScopeIsEmpty());
}

// Linux-differs: with no profile left, Mac makes or reuses a profile of
// the agent's own (ensureAgentFallbackProfile, AgentSpaceManager.swift:
// 591-609); Windows refuses (phi_verbs_lifecycle.cc:263, an empty
// resolved id), and so does Linux.
TEST_F(AgentProfilesTest, WithNoProfileLeftCreateIsRefused) {
  Start();
  browsers_.disallowed = {"Default", "Profile 1", "Profile 2"};
  ExpectNotAllowed(Run("agentSpace.create", Task("t1")));
  EXPECT_EQ(0, browsers_.requests);
}

// Mac: no profile matches, the create fails by itself (AgentSpaceRouter.
// swift:190-193, AgentSpaceManager.swift:699-703); Windows's framework
// refuses an unknown id (create_failed). Nothing is asked for.
TEST_F(AgentProfilesTest, AnUnknownProfileFailsTheCreate) {
  Start();
  Answer* answer =
      Run("agentSpace.create", R"({"taskId":"t1","profileId":"Nobody"})");
  ASSERT_TRUE(answer->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, answer->result.code);
  EXPECT_EQ(0, browsers_.requests);
}

// Windows phi_verbs_lifecycle.cc:255-262 and the settings page's sentence
// (Mac DeveloperSettingsView.swift:521-535): a Space already open in a
// profile switched off since keeps working; only the next new one is
// refused. The list is read at each create: no restart.
TEST_F(AgentProfilesTest, ATaskOutlivesItsProfileBeingSwitchedOff) {
  Start();
  Runs(R"({"taskId":"t1","profileId":"Profile 2"})", 300);
  browsers_.disallowed = {"Profile 2"};
  EXPECT_TRUE(Run("agentSpace.ping", Task("t1"))->result.ok);
  Answer* again =
      Run("agentSpace.create", R"({"taskId":"t1","profileId":"Profile 2"})");
  ASSERT_TRUE(again->came);
  EXPECT_EQ(R"({"ownership":"agent","spaceId":"agentspace-1","windowId":300})",
            again->result.fields_json);
  ExpectNotAllowed(
      Run("agentSpace.create", R"({"taskId":"t2","profileId":"Profile 2"})"));
  EXPECT_EQ(1, browsers_.requests);
  EXPECT_TRUE(browsers_.closed.empty());
}

// Mac AgentSpaceRouter.swift:214-237, Windows phi_verbs_lifecycle.cc:
// 523-553: every profile, in the framework's order (the settings page's),
// with the three fields and nothing else; no task needed.
TEST_F(AgentProfilesTest, ListProfilesHasEveryProfileAndWhetherAgentsMayUseIt) {
  Start();
  browsers_.disallowed = {"Profile 1", "Gone"};
  Answer* answer = Run("agentSpace.listProfiles", "{}", kCapB);
  ASSERT_TRUE(answer->came);
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(
      R"({"profiles":[)"
      R"({"agentSpacesAllowed":true,"displayName":"Person 1","profileId":"Default"},)"
      R"({"agentSpacesAllowed":false,"displayName":"Work","profileId":"Profile 1"},)"
      R"({"agentSpacesAllowed":true,"displayName":"Home","profileId":"Profile 2"}]})",
      answer->result.fields_json);
}

// Mac createAgentSpace (AgentSpaceManager.swift:745): a persistent task has
// no keep-alive deadline.
TEST_F(AgentProfilesTest, APersistentTaskNeverExpires) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true})", 300);
  for (int i = 0; i < 40; ++i) {
    Pass(10'000);
  }
  EXPECT_TRUE(browsers_.closed.empty());
  const std::string list = List();
  EXPECT_NE(std::string::npos, list.find(R"("persistent":true)"));
  EXPECT_NE(std::string::npos,
            list.find(R"("keepAliveRemainingSeconds":null)"));
}

// Linux-differs, the Windows form (phi_agent_space_manager.cc:481-512
// CompleteTask; re-bind phi_verbs_lifecycle.cc:211-253; PhiAgentSpaces::Create
// phi_agent_spaces.cc:46-60): completing a persistent task keeps its
// Browser and pages, it is listed as completed, and a later create of the
// same task answers the same ids and runs it again. Mac closes the window
// and re-opens the Space from its stored tabs (AgentSpaceManager.swift:
// 1404-1441, :669-692, :851-943); a Linux agent task has no stored Space in
// this cut.
TEST_F(AgentProfilesTest, ACompletedPersistentTaskKeepsItsBrowserAndRebinds) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true})", 300);
  EXPECT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_NE(std::string::npos, List().find(R"("status":"completed")"));
  EXPECT_FALSE(ScopeIsEmpty()) << "its pages stay the agent's";
  Pass(200'000);
  Answer* again = Run("agentSpace.create", Task("keep"));
  ASSERT_TRUE(again->came);
  EXPECT_EQ(R"({"ownership":"agent","spaceId":"agentspace-1","windowId":300})",
            again->result.fields_json);
  EXPECT_EQ(1, browsers_.requests);
  EXPECT_NE(std::string::npos, List().find(R"("status":"running")"));
}

// Windows CompleteTask (phi_agent_space_manager.cc:481-512): keep
// (default true) false ends a persistent task
// as any task ends.
TEST_F(AgentProfilesTest, CompleteWithKeepFalseEndsAPersistentTask) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true})", 300);
  EXPECT_TRUE(Run("agentSpace.complete", R"({"taskId":"keep","keep":false})")
                  ->result.ok);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})", List());
}

// Completed before its Browser came: there is no Browser to keep, so it
// ends as any task completed on its way does (CompleteOfATaskOnItsWay
// FailsItsCreate); Windows has no record before the window arrives
// (phi_verbs_lifecycle.cc:270-298).
TEST_F(AgentProfilesTest, APersistentTaskCompletedOnItsWayEnds) {
  Start();
  Answer* create =
      Run("agentSpace.create", R"({"taskId":"keep","persistent":true})");
  EXPECT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  ASSERT_TRUE(create->came);
  EXPECT_EQ(AgentErrorCode::kCreateFailed, create->result.code);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})", List());
  AgentArrives(300);
  host_.RunTasks();
  EXPECT_EQ(std::vector<int64_t>{300}, host_.forced_closes);
}

// A non-persistent task ignores keep (Mac taskDidComplete,
// AgentSpaceManager.swift:1396-1403).
TEST_F(AgentProfilesTest, KeepDoesNotKeepAnOrdinaryTask) {
  Start();
  TaskRuns();
  EXPECT_TRUE(
      Run("agentSpace.complete", R"({"taskId":"t1","keep":true})")->result.ok);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// A failed completion is kept as failed (Windows CompleteTask,
// phi_agent_space_manager.cc:481-512: status
// "failed", the message for the pill).
TEST_F(AgentProfilesTest, AFailedPersistentTaskIsListedFailed) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true})", 300);
  EXPECT_TRUE(Run("agentSpace.complete",
                  R"({"taskId":"keep","status":"error","message":"m"})")
                  ->result.ok);
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_NE(std::string::npos, List().find(R"("status":"failed")"));
}

// As any task of someone else (Mac AgentSpaceManager.swift:626-633).
TEST_F(AgentProfilesTest, AnotherCapabilityCannotRebindACompletedTask) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true})", 300);
  EXPECT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  EXPECT_EQ(AgentErrorCode::kCreateFailed,
            Run("agentSpace.create", Task("keep"), kCapB)->result.code);
  EXPECT_EQ(R"({"tasks":[],"transcriptMirror":false})", List(kCapB));
  EXPECT_NE(std::string::npos, List().find(R"("status":"completed")"));
}

// Mac AgentSpaceManager.swift:669-683: a completed persistent task is not
// re-entered in a profile switched off since (create_failed). A live task
// keeps working (ATaskOutlivesItsProfileBeingSwitchedOff).
TEST_F(AgentProfilesTest, ACompletedTaskIsNotReenteredInAProfileSwitchedOff) {
  Start();
  Runs(R"({"taskId":"keep","persistent":true,"profileId":"Profile 2"})", 300);
  EXPECT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  browsers_.disallowed = {"Profile 2"};
  EXPECT_EQ(AgentErrorCode::kCreateFailed,
            Run("agentSpace.create", Task("keep"))->result.code);
  EXPECT_NE(std::string::npos, List().find(R"("status":"completed")"));
}

// Windows phi_verbs_lifecycle.cc:283-287 (the payload's agentName; Mac
// takes it from the connection's identity, which Linux's single switch
// does not have); Mac lists it as given (AgentSpaceRouter.swift:286).
TEST_F(AgentProfilesTest, TheAgentsNameIsListedAsGiven) {
  Start();
  Runs(R"({"taskId":"t1","agentName":"Claude Code"})", 300);
  Runs(Task("t2"), 301);
  const std::string list = List();
  EXPECT_NE(std::string::npos, list.find(R"("agentName":"Claude Code")"));
  EXPECT_NE(std::string::npos, list.find(R"("agentName":"")"));
}

// --- The two JavaScript-dialog verbs ----------------------------------------

// Windows phi_verbs_lifecycle.cc:894-918 answers {open, type?, message?} from
// the framework's state; the skill reads it on every attach
// (helpers.mjs:1296-1334). A page of the caller's task only.
class DialogVerbsTest : public AgentSpacesTest {
 protected:
  void PagesExist() {
    Start();
    TaskRuns();
    browsers_.tabs = {{"agent-page", 41}, {"user-page", 1}};
  }
  static std::string Target(const char* id) {
    return std::string("{\"targetId\":\"") + id + "\"}";
  }
};

TEST_F(DialogVerbsTest, StateOfTheCallersPageSaysOpenWithItsType) {
  PagesExist();
  browsers_.dialogs["agent-page"] =
      R"({"found":true,"open":true,"type":"confirm","message":"sure?"})";
  Answer* answer =
      Run("agentSpace.getJavaScriptDialogState", Target("agent-page"));
  ASSERT_TRUE(answer->came);
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"message":"sure?","open":true,"type":"confirm"})",
            answer->result.fields_json);
}

TEST_F(DialogVerbsTest, StateWithATabModalDialogHasNoMessage) {
  PagesExist();
  browsers_.dialogs["agent-page"] =
      R"({"found":true,"open":true,"type":"alert"})";
  EXPECT_EQ(R"({"open":true,"type":"alert"})",
            Run("agentSpace.getJavaScriptDialogState", Target("agent-page"))
                ->result.fields_json);
}

TEST_F(DialogVerbsTest, StateWithNoDialogIsNotOpen) {
  PagesExist();
  browsers_.dialogs["agent-page"] = R"({"found":true,"open":false})";
  Answer* answer =
      Run("agentSpace.getJavaScriptDialogState", Target("agent-page"));
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"open":false})", answer->result.fields_json);
}

// A page that is not the caller's, and an id that names nothing, answer the
// same and the framework is never asked about them (nothing is revealed).
TEST_F(DialogVerbsTest, StateOfAnyOtherTargetIsUnknownTargetAndNotAsked) {
  PagesExist();
  browsers_.dialogs["user-page"] =
      R"({"found":true,"open":true,"type":"alert"})";
  for (const char* id : {"user-page", "no-such-page"}) {
    SCOPED_TRACE(id);
    Answer* answer = Run("agentSpace.getJavaScriptDialogState", Target(id));
    ASSERT_TRUE(answer->came);
    EXPECT_FALSE(answer->result.ok);
    // Windows folds the reason unknown_target into invalid_payload
    // (phi_verb_registry.cc:70) and names it on the wire.
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer->result.code);
    EXPECT_EQ("unknown_target", answer->result.reason);
  }
  // Another capability's own page is not visible to the caller either.
  EXPECT_EQ(
      AgentErrorCode::kInvalidPayload,
      Run("agentSpace.getJavaScriptDialogState", Target("agent-page"), kCapB)
          ->result.code);
  EXPECT_TRUE(browsers_.state_asked.empty());
}

TEST_F(DialogVerbsTest, HandleClosesTheCallersDialogAndPassesTheTextOn) {
  PagesExist();
  browsers_.dialogs["agent-page"] =
      R"({"found":true,"open":true,"type":"prompt","message":"name?"})";
  Answer* answer =
      Run("agentSpace.handleJavaScriptDialog",
          R"({"targetId":"agent-page","accept":true,"promptText":"Ada"})");
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"handled":true})", answer->result.fields_json);
  ASSERT_EQ(1u, browsers_.handle_calls.size());
  EXPECT_EQ("agent-page", browsers_.handle_calls[0].target);
  EXPECT_TRUE(browsers_.handle_calls[0].accept);
  EXPECT_EQ(std::optional<std::string>("Ada"),
            browsers_.handle_calls[0].prompt_text);
}

// Windows :925-928: accept defaults to false, promptText to none.
TEST_F(DialogVerbsTest, HandleDismissesByDefaultWithoutText) {
  PagesExist();
  browsers_.dialogs["agent-page"] =
      R"({"found":true,"open":true,"type":"confirm"})";
  ASSERT_TRUE(Run("agentSpace.handleJavaScriptDialog", Target("agent-page"))
                  ->result.ok);
  ASSERT_EQ(1u, browsers_.handle_calls.size());
  EXPECT_FALSE(browsers_.handle_calls[0].accept);
  EXPECT_FALSE(browsers_.handle_calls[0].prompt_text.has_value());
}

TEST_F(DialogVerbsTest, HandleWithNoDialogIsNotHandled) {
  PagesExist();
  browsers_.dialogs["agent-page"] = R"({"found":true,"open":false})";
  Answer* answer =
      Run("agentSpace.handleJavaScriptDialog", Target("agent-page"));
  ASSERT_TRUE(answer->result.ok);
  EXPECT_EQ(R"({"handled":false})", answer->result.fields_json);
}

// The user's page is never touched, whatever its id and whatever dialog it
// shows; neither is an unknown id or another capability's page.
TEST_F(DialogVerbsTest, HandleNeverTouchesAPageThatIsNotTheCallers) {
  PagesExist();
  browsers_.dialogs["user-page"] =
      R"({"found":true,"open":true,"type":"alert"})";
  for (const char* id : {"user-page", "no-such-page"}) {
    SCOPED_TRACE(id);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload,
              Run("agentSpace.handleJavaScriptDialog",
                  std::string("{\"targetId\":\"") + id + "\",\"accept\":true}")
                  ->result.code);
  }
  EXPECT_EQ(
      AgentErrorCode::kInvalidPayload,
      Run("agentSpace.handleJavaScriptDialog", Target("agent-page"), kCapB)
          ->result.code);
  EXPECT_TRUE(browsers_.handle_calls.empty());
}

// The framework refusing (no dialog manager) is unknown_target as Windows
// :929-931.
TEST_F(DialogVerbsTest, HandleTheFrameworkRefusesIsUnknownTarget) {
  PagesExist();
  browsers_.dialogs["agent-page"] =
      R"({"found":true,"open":true,"type":"alert"})";
  browsers_.handle_refuses = true;
  Answer* answer =
      Run("agentSpace.handleJavaScriptDialog", Target("agent-page"));
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer->result.code);
  EXPECT_EQ("unknown_target", answer->result.reason);
}

// Windows phi_verb_registry.cc:623-632: targetId is a required string,
// accept a bool, promptText a string.
TEST_F(DialogVerbsTest, BadPayloadsAreInvalidPayload) {
  PagesExist();
  const char* const kBad[] = {"{}", R"({"targetId":5})", "not json",
                              R"({"targetId":"agent-page","accept":"yes"})",
                              R"({"targetId":"agent-page","promptText":3})"};
  for (const char* payload : kBad) {
    SCOPED_TRACE(payload);
    EXPECT_EQ(AgentErrorCode::kInvalidPayload,
              Run("agentSpace.handleJavaScriptDialog", payload)->result.code);
  }
  EXPECT_EQ(AgentErrorCode::kInvalidPayload,
            Run("agentSpace.getJavaScriptDialogState", "{}")->result.code);
  EXPECT_TRUE(browsers_.handle_calls.empty());
  EXPECT_TRUE(browsers_.state_asked.empty());
}

// Neither names a task: Windows kScopeNone (phi_verb_registry.cc:1309-1316),
// so neither keeps anything alive.
TEST_F(DialogVerbsTest, NeitherVerbKeepsATaskAlive) {
  PagesExist();
  browsers_.dialogs["agent-page"] = R"({"found":true,"open":false})";
  for (int i = 0; i < 10; ++i) {
    Pass(10'000);
  }
  ASSERT_TRUE(Run("agentSpace.getJavaScriptDialogState", Target("agent-page"))
                  ->result.ok);
  ASSERT_TRUE(Run("agentSpace.handleJavaScriptDialog", Target("agent-page"))
                  ->result.ok);
  Pass(10'000);
  Pass(10'000);
  Pass(10'000);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// --- Who holds control -----------------------------------------------------

class AgentControlTest : public AgentSpacesTest {
 protected:
  std::string Owner(const char* task_id) {
    return Run("agentSpace.getOwnership", Task(task_id))->result.fields_json;
  }
  static std::string Flip(const char* task_id, const char* owner) {
    return std::string(kCapA) + " agentSpace.ownershipChanged " +
           R"({"owner":")" + owner + R"(","taskId":")" + task_id + "\"}";
  }
  // The clock moves on by whole ticks of the sweep.
  void Ticks(int count) {
    for (int i = 0; i < count; ++i) {
      Pass(10'000);
    }
  }
};

// Mac handleHandoff (AgentSpaceRouter.swift:548-561) and takeControl
// (AgentSpaceManager.swift:963-984): the user's; the framework is told the
// agent no longer drives; the driver hears it; the message is kept for the
// prompt.
TEST_F(AgentControlTest, AHandoffGivesTheUserControl) {
  Start();
  TaskRuns();
  observer_.events.clear();
  Answer* answer = Run("agentSpace.handoff",
                       R"({"taskId":"t1","message":"Sign in, please"})");
  ASSERT_TRUE(answer->came);
  EXPECT_TRUE(answer->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"user"})", Owner("t1")));
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, false}}),
            browsers_.modes);
  EXPECT_EQ(std::vector<std::string>{Flip("t1", "user")}, observer_.events);
  EXPECT_EQ("Sign in, please", Model(tasks(), "t1")->handoff_message);
}

// Mac AgentSpaceManager.swift:384-399, :468-481: no clock
// runs while the user holds control.
TEST_F(AgentControlTest, TheUsersControlNeverExpires) {
  Start();
  TaskRuns();
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1"))->result.ok);
  Ticks(400);
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_TRUE(JsonEq(R"({"owner":"user"})", Owner("t1")));
}

// Mac resumeAgentControl (AgentSpaceManager.swift:1153-1171; Windows
// VerbAgentTakeover, phi_verbs_lifecycle.cc:380-391): the caller's task
// flips back without any check of the user's word; the framework, the
// driver and a fresh 120 s round follow.
TEST_F(AgentControlTest, ATakeoverFlipsBackWithADrivingRound) {
  Start();
  TaskRuns();
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1"))->result.ok);
  Ticks(50);
  observer_.events.clear();
  browsers_.modes.clear();
  Answer* answer = Run("agentSpace.takeover", Task("t1"));
  ASSERT_TRUE(answer->came);
  EXPECT_TRUE(answer->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"agent"})", Owner("t1")));
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, true}}),
            browsers_.modes);
  EXPECT_EQ(std::vector<std::string>{Flip("t1", "agent")}, observer_.events);
  Ticks(11);
  EXPECT_TRUE(browsers_.closed.empty());
  Ticks(2);
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
}

// Mac :1156: already the agent's, the takeover is ok and changes nothing.
TEST_F(AgentControlTest, ATakeoverOfTheAgentsOwnTaskIsQuiet) {
  Start();
  TaskRuns();
  observer_.events.clear();
  EXPECT_TRUE(Run("agentSpace.takeover", Task("t1"))->result.ok);
  EXPECT_TRUE(browsers_.modes.empty());
  EXPECT_TRUE(observer_.events.empty());
}

// Mac callerMayControl (AgentSpaceRouter.swift:52-57): another driver's
// task and an unknown one are unknown tasks, and nothing changes.
TEST_F(AgentControlTest, AnotherDriversTaskIsUnknown) {
  Start();
  TaskRuns();
  observer_.events.clear();
  for (const char* verb : {"agentSpace.handoff", "agentSpace.takeover"}) {
    EXPECT_EQ(AgentErrorCode::kUnknownTask,
              Run(verb, Task("t1"), kCapB)->result.code)
        << verb;
    EXPECT_EQ(AgentErrorCode::kUnknownTask,
              Run(verb, Task("nope"))->result.code)
        << verb;
  }
  EXPECT_TRUE(JsonEq(R"({"owner":"agent"})", Owner("t1")));
  EXPECT_TRUE(browsers_.modes.empty());
  EXPECT_TRUE(observer_.events.empty());
}

// Mac taskDidComplete (AgentSpaceManager.swift:1422-1423) and Windows
// CompleteTask (phi_agent_space_manager.cc:497-500): a completed task's
// Browser is nobody's to drive; the next create of a kept one drives it
// again (Windows NoteAgentDriving at the re-bind,
// phi_verbs_lifecycle.cc:234).
TEST_F(AgentControlTest, AKeptTaskIsNotDrivenUntilItRunsAgain) {
  Start();
  Run("agentSpace.create", R"({"taskId":"keep","persistent":true})");
  AgentArrives(300);
  host_.RunTasks();
  ASSERT_TRUE(Run("agentSpace.handoff", Task("keep"))->result.ok);
  browsers_.modes.clear();
  ASSERT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, false}}),
            browsers_.modes);
  browsers_.modes.clear();
  ASSERT_TRUE(Run("agentSpace.create", Task("keep"))->came);
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, true}}),
            browsers_.modes);
}

// Mac's completed task has no record any more (AgentSpaceManager.swift:
// 1427-1436); a kept one here is nobody's to drive (Windows CompleteTask
// sets its owner to the agent, phi_agent_space_manager.cc:500): a handoff
// or a takeover moves nothing until it runs again.
TEST_F(AgentControlTest, AKeptCompletedTaskDoesNotChangeHands) {
  Start();
  Run("agentSpace.create", R"({"taskId":"keep","persistent":true})");
  AgentArrives(300);
  host_.RunTasks();
  ASSERT_TRUE(Run("agentSpace.complete", Task("keep"))->result.ok);
  browsers_.modes.clear();
  observer_.events.clear();
  EXPECT_TRUE(Run("agentSpace.handoff", Task("keep"))->result.ok);
  EXPECT_TRUE(Run("agentSpace.takeover", Task("keep"))->result.ok);
  EXPECT_TRUE(JsonEq(R"({"owner":"agent"})", Owner("keep")));
  EXPECT_TRUE(browsers_.modes.empty());
  EXPECT_TRUE(observer_.events.empty());
}

// Windows dismisses the handoff prompt when control goes back to the agent
// (phi_agent_space_manager.cc:470, :539): its message goes with it.
TEST_F(AgentControlTest, TheHandoffMessageGoesWhenTheAgentHasControlAgain) {
  Start();
  TaskRuns();
  ASSERT_TRUE(
      Run("agentSpace.handoff", R"({"taskId":"t1","message":"Sign in"})")
          ->result.ok);
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1"))->result.ok);
  EXPECT_EQ("", Model(tasks(), "t1")->handoff_message);
}

// Mac :1550-1555: an ended task's flip is dropped; the driver learns of
// the end from list.
TEST_F(AgentControlTest, AnEndedTaskSendsNoEvent) {
  Start();
  TaskRuns();
  observer_.events.clear();
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1"))->result.ok);
  EXPECT_TRUE(observer_.events.empty());
}

// --- "Open Link in Space" --------------------------------------------------

// The row of Space `id` in the list published last, "" for none.
std::string MenuRow(const std::vector<std::string>& menus,
                    const std::string& id) {
  if (menus.empty()) {
    return "";
  }
  const size_t at = menus.back().find("\"id\":\"" + id + "\"");
  if (at == std::string::npos) {
    return "";
  }
  const size_t from = menus.back().rfind('{', at);
  return menus.back().substr(from, menus.back().find('}', at) - from + 1);
}

// The agent Spaces trail the list (Mac's spaces hold them after the others,
// SpaceManager.swift:8978-8988), with the Browser of the one a window shows.
TEST_F(AgentSpacesTest, ItsSpaceIsInTheOpenLinkList) {
  Start();
  TaskRuns();
  const std::string row = MenuRow(instances_.space_menus, "agentspace-1");
  ASSERT_FALSE(row.empty());
  EXPECT_NE(row.find("\"windowId\":0"), std::string::npos) << row;
  EXPECT_LT(instances_.space_menus.back().find("\"id\":\"s3\""),
            instances_.space_menus.back().find("\"id\":\"agentspace-1\""));
  Page(first_, R"({"v":1,"type":"space_select","space_id":"agentspace-1"})");
  EXPECT_NE(
      MenuRow(instances_.space_menus, "agentspace-1").find("\"windowId\":300"),
      std::string::npos);
}

// A link opened into an agent Space from its own window opens in the task's
// Browser (Mac activate, the .local route, SpaceManager.swift:10059-10064).
TEST_F(AgentSpacesTest, ALinkOpenedIntoItsSpaceOpensInItsBrowser) {
  Start();
  TaskRuns();
  controller_.RouteUrlToSpace("agentspace-1", "http://localhost/", 100);
  host_.RunTasks();
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
  EXPECT_EQ(1, tabs_.CountCalls("open_bypass 300 http://localhost/"));
}

// From another Phi window: the window that hosts it shows it, and the link
// opens in the window it came from (Mac .surfaceInHost, :10074-10090, then
// the fallback of the open, :8145-8160).
TEST_F(AgentSpacesTest, ALinkFromAnotherWindowSurfacesItWhereItLives) {
  Start();
  const ShellId second = SecondWindow(600);
  controller_.OnShellActivated(first_);
  TaskRuns();
  controller_.RouteUrlToSpace("agentspace-1", "http://localhost/", 600);
  host_.RunTasks();
  EXPECT_EQ("agentspace-1", CurrentOf(first_));
  EXPECT_NE("agentspace-1", CurrentOf(second));
  EXPECT_EQ(1, tabs_.CountCalls("open_bypass 600 http://localhost/"));
}

}  // namespace
}  // namespace phi_client
