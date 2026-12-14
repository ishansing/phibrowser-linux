// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// With "Allow agents to operate your Spaces" on,
// the agent's debugging scope holds, besides its own task windows, the
// Browsers of the user Spaces it named, in every normal Phi window; never an
// incognito one. A Space is named by a verb that carries it as its scope
// (Windows phi_verb_registry.cc rows of kAny) once the verb passed its checks
// and the Space had a Browser (Windows AuthorizeVerb, GrantSpace,
// phi_control_dispatcher.cc:1013-1015, :1051-1053); the names hold for the
// launch's one capability until the browser quits and count only while the
// switch is on (VisibleWindows, :1084-1107). The scope is published again
// whenever it changes (a first naming, the switch, a Browser of a named
// Space that comes or goes), before the answer of the verb that named.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_user_space.h"
#include "client/agent_user_space_open.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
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
using phi_framework::WindowKind;

constexpr char kCap[] = "capability-a";

// The framework's part of the agent tasks: the switch's preferences, agent
// Browsers on request, and target ids "target-<tab id>".
class ScopeBrowsers : public AgentBrowsers {
 public:
  uint64_t RequestAgentBrowser(const std::string&) override {
    return next_token++;
  }
  std::vector<ProfileInfo> Profiles() override {
    return {{"Default", "Your Phi", true}};
  }
  std::vector<std::string> DisallowedProfiles() override { return {}; }
  void CloseBrowser(int64_t) override {}
  int32_t TabOfTarget(const std::string& target_id) override {
    const std::string prefix = "target-";
    return target_id.rfind(prefix, 0) == 0
               ? std::stoi(target_id.substr(prefix.size()))
               : -1;
  }
  // Every target the framework is asked about answers: the scope alone
  // decides what the verb reaches.
  std::string JavaScriptDialogState(const std::string& target_id) override {
    dialog_asked.push_back(target_id);
    return R"({"found":true,"open":false})";
  }
  bool HandleJavaScriptDialog(const std::string& target_id,
                              bool,
                              const std::optional<std::string>&,
                              bool* handled) override {
    dialog_asked.push_back(target_id);
    *handled = true;
    return true;
  }
  void SetAgentMode(int64_t, bool) override {}
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  const GlobalPreferences* Preferences() override { return &preferences; }

  FakePreferences preferences;
  uint64_t next_token = 7000;
  std::vector<std::string> dialog_asked;
};

// openTab's and the layout verbs' side: the same switch, nothing else.
class ScopeTabs : public UserSpaceTabs {
 public:
  explicit ScopeTabs(FakePreferences& preferences)
      : preferences_(preferences) {}
  std::optional<AgentErrorCode> UserSpaceRefusal() override {
    return AgentUserSpaceOperationsRefusal(&preferences_);
  }
  void SetAgentDriveContext(const std::string&) override {}
  void OpenTabBypassingRouting(int64_t, const std::string& url) override {
    opened.push_back(url);
  }
  int32_t ActiveTab(int64_t) override { return -1; }
  bool ActivateTab(int64_t, int32_t) override { return false; }

  std::vector<std::string> opened;

 private:
  FakePreferences& preferences_;
};

// What the agent channel is told: every snapshot, in order.
class RecordingObserver : public AgentTaskObserver {
 public:
  void OnAgentTasksChanged(const AgentTaskSnapshot& snapshot) override {
    snapshots.push_back(snapshot);
  }
  void OnAgentEvent(const std::string&,
                    const std::string&,
                    const std::string&) override {}

  // The windows of `owner` in the last snapshot, sorted.
  std::vector<int64_t> ScopeOf(const std::string& owner) const {
    if (snapshots.empty()) {
      return {};
    }
    auto it = snapshots.back().windows.find(owner);
    if (it == snapshots.back().windows.end()) {
      return {};
    }
    std::vector<int64_t> windows = it->second;
    std::sort(windows.begin(), windows.end());
    return windows;
  }

  std::vector<AgentTaskSnapshot> snapshots;
};

class AgentScopeTest : public IncognitoSpaceTest {
 protected:
  AgentScopeTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetUserSpaceTabs(&tabs_side_);
  }

  // The first Phi window (default-space, Browser 100, tabs 1 to 3) with the
  // channel watching.
  void StartWatched() {
    Start();
    controller_.agent_tasks()->SetAgentTaskObserver(&observer_);
  }
  // The user turns the switch (the Developer page stores it, then the
  // settings are pushed).
  void Switch(bool on) {
    browsers_.preferences.SetSetting(kAgentUserSpaceOperationsEnabled, on);
    controller_.AgentSettingsChanged();
    host_.RunTasks();
  }
  // The verb as the channel runs it on the UI thread; its reply. Records
  // whether the scope had `window` when the reply came.
  AgentVerbResult Run(const std::string& type,
                      const std::string& payload,
                      int64_t window = 0,
                      const std::string& capability = kCap) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    principal.connection = 4;
    std::optional<AgentVerbResult> answer;
    controller_.agent_tasks()->RunAgentVerb(
        principal, type, payload, [&](const AgentVerbResult& result) {
          EXPECT_FALSE(answer.has_value()) << "replied twice";
          answer = result;
          const std::vector<int64_t> scope = observer_.ScopeOf(kCap);
          scoped_at_reply_ =
              std::find(scope.begin(), scope.end(), window) != scope.end();
        });
    host_.RunTasks();
    EXPECT_TRUE(answer.has_value()) << type << " was not answered";
    return answer.value_or(AgentVerbResult());
  }
  AgentVerbResult ListTabs(const std::string& space) {
    return Run("agentSpace.spaces.listTabs", R"({"spaceId":")" + space + "\"}");
  }
  // Ctrl+2 in the first window: s2's Browser 400 arrives, tabs 41 to 43.
  void OpenS2() {
    Key(first_, 100, kVk1 + 1, kCtrl);
    Arrives(400);
    Renumber(400, 41);
  }
  // A second Phi window showing default-space with Browser 500, tabs 51 to
  // 53.
  ShellId SecondWindow() {
    tabs_.windows[500] = ThreeTabs();
    Renumber(500, 51);
    const ShellId second = framework_.ChromiumBrowser(500);
    host_.RunTasks();
    controller_.OnShellPageReady(second);
    controller_.OnOverlayReady(second);
    host_.RunTasks();
    return second;
  }
  void Renumber(int64_t window, int32_t first) {
    int32_t id = first;
    for (TabItem& tab : tabs_.windows[window].items) {
      tab.id = id++;
    }
  }
  // An agent task "t1" whose Browser 300 came, with tab 31; or another
  // capability's task in Browser `window` with tab `window / 10 + 1`.
  void AgentTaskRuns(const std::string& capability = kCap,
                     const std::string& task = "t1",
                     int64_t window = 300) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    // Answered once its Browser came, from a later task.
    controller_.agent_tasks()->RunAgentVerb(principal, "agentSpace.create",
                                            R"({"taskId":")" + task + "\"}",
                                            [](const AgentVerbResult&) {});
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = static_cast<int32_t>(window / 10 + 1);
    tab.active = true;
    snapshot.items = {tab};
    tabs_.windows[window] = snapshot;
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }
  std::vector<int64_t> Scope() const { return observer_.ScopeOf(kCap); }
  std::vector<bool> Visible(const std::vector<int32_t>& tabs) {
    std::vector<AgentTargetRef> targets;
    targets.reserve(tabs.size());
    for (int32_t tab : tabs) {
      targets.push_back({"target-" + std::to_string(tab), "page"});
    }
    return controller_.agent_tasks()->AgentTargetsVisible(kCap, targets);
  }

  ScopeBrowsers browsers_;
  ScopeTabs tabs_side_{browsers_.preferences};
  RecordingObserver observer_;
  bool scoped_at_reply_ = false;
};

using Windows = std::vector<int64_t>;

// Nothing named, nothing of the user's; the own task window only.
// Guard: true before the named scope existed.
TEST_F(AgentScopeTest, NothingNamedHoldsOnlyTheTasksOwnWindow) {
  StartWatched();
  Switch(true);
  EXPECT_EQ(Scope(), Windows());
  AgentTaskRuns();
  EXPECT_EQ(Scope(), Windows({300}));
}

// Windows WR:1536, kAny: spaces.listTabs names its Space; the scope
// is published before its answer (the agent attaches right after it).
TEST_F(AgentScopeTest, ListTabsNamesItsSpaceBeforeItAnswers) {
  StartWatched();
  Switch(true);
  AgentTaskRuns();
  ASSERT_TRUE(
      Run("agentSpace.spaces.listTabs", R"({"spaceId":"default-space"})", 100)
          .ok);
  EXPECT_TRUE(scoped_at_reply_);
  EXPECT_EQ(Scope(), Windows({100, 300}));
}

// With no task at all, the capability gets a scope of its own.
TEST_F(AgentScopeTest, ANamingWithoutATaskScopesTheCapability) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  EXPECT_EQ(Scope(), Windows({100}));
}

// A refused verb names nothing: the switch off, then a Space with no
// Browser (Windows: the scope is not valid, WD:929-941).
TEST_F(AgentScopeTest, ARefusedListTabsNamesNothing) {
  StartWatched();
  EXPECT_EQ(ListTabs("default-space").code,
            AgentErrorCode::kUserSpaceOperationsDisabled);
  Switch(true);
  EXPECT_EQ(Scope(), Windows());
  EXPECT_EQ(ListTabs("s2").code, AgentErrorCode::kSpaceNotOpen);
  OpenS2();
  EXPECT_EQ(Scope(), Windows());
  EXPECT_EQ(Run("agentSpace.spaces.listTabs",
                R"({"spaceId":"default-space","windowId":400})")
                .code,
            AgentErrorCode::kWindowNotOpen);
  EXPECT_EQ(Scope(), Windows());
}

// Every verb of the table refused by the switch names nothing: after the
// switch is turned on the scope is still empty. A guard: each verb checks
// the switch before it resolves its Space.
TEST_F(AgentScopeTest, EveryNamingVerbRefusedByTheSwitchNamesNothing) {
  StartWatched();
  for (const char* type :
       {"agentSpace.spaces.listTabs", "agentSpace.spaces.openTab",
        "agentSpace.tabGroups.list", "agentSpace.splitView.list",
        "agentSpace.downloads.list", "agentSpace.bookmarks.list",
        "agentSpace.bookmarks.add"}) {
    EXPECT_EQ(Run(type, R"({"spaceId":"default-space","url":"http://a/",)"
                        R"("title":"A"})")
                  .code,
              AgentErrorCode::kUserSpaceOperationsDisabled)
        << type;
  }
  Switch(true);
  EXPECT_EQ(Scope(), Windows());
}

// Windows' kScopeNone rows (WR:1496, :1554, :1559, :1501, :1567) name
// nothing: spaces.list, focus, activate, create, update.
TEST_F(AgentScopeTest, TheVerbsWithoutAScopeNameNothing) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(Run("agentSpace.spaces.list", "{}").ok);
  ASSERT_TRUE(Run("agentSpace.spaces.focus", "{}").ok);
  ASSERT_TRUE(
      Run("agentSpace.spaces.activate", R"({"spaceId":"default-space"})").ok);
  Run("agentSpace.spaces.update", R"({"spaceId":"default-space","name":"N"})");
  Run("agentSpace.bookmarks.addFolder",
      R"({"spaceId":"default-space","title":"F"})");
  Run("agentSpace.pinnedTabs.list", R"({"spaceId":"default-space"})");
  EXPECT_EQ(Scope(), Windows());
}

// Windows WR:1542 (kAny): openTab into a Space with a Browser names it.
TEST_F(AgentScopeTest, OpenTabIntoAnOpenSpaceNamesIt) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(Run("agentSpace.spaces.openTab",
                  R"({"spaceId":"default-space","url":"http://a/"})", 100)
                  .ok);
  EXPECT_TRUE(scoped_at_reply_);
  EXPECT_EQ(Scope(), Windows({100}));
}

// Windows: openTab into a Space with no Browser is out of scope at the gate
// (space_not_open) and names nothing; the Browser it opens is not in the
// scope.
TEST_F(AgentScopeTest, OpenTabThatOpensTheSpacesBrowserNamesNothing) {
  StartWatched();
  Switch(true);
  std::optional<AgentVerbResult> answer;
  AgentPrincipal principal;
  principal.protocol = 2;
  principal.capability_id = kCap;
  principal.capabilities = kAgentSpaceCapability;
  controller_.agent_tasks()->RunAgentVerb(
      principal, "agentSpace.spaces.openTab",
      R"({"spaceId":"s2","url":"http://a/"})",
      [&](const AgentVerbResult& result) { answer = result; });
  host_.RunTasks();
  Arrives(400);
  ASSERT_TRUE(answer.has_value());
  ASSERT_TRUE(
      answer.value_or(AgentVerbResult::Fail(AgentErrorCode::kInternal)).ok);
  EXPECT_EQ(Scope(), Windows());
}

// Windows WR:1881-1982 (kAny): the tab group, split and download verbs
// with a spaceId name it.
TEST_F(AgentScopeTest, TheLayoutVerbsNameTheirSpace) {
  StartWatched();
  Switch(true);
  ASSERT_EQ(Run("agentSpace.tabGroups.list", R"({"spaceId":"s2"})").code,
            AgentErrorCode::kSpaceNotOpen);
  EXPECT_EQ(Scope(), Windows());
  OpenS2();
  ASSERT_TRUE(Run("agentSpace.tabGroups.list", R"({"spaceId":"s2"})").ok);
  EXPECT_EQ(Scope(), Windows({400}));
  ASSERT_TRUE(
      Run("agentSpace.splitView.list", R"({"spaceId":"default-space"})").ok);
  EXPECT_EQ(Scope(), Windows({100, 400}));
}

TEST_F(AgentScopeTest, TheDownloadVerbsNameTheirSpace) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(
      Run("agentSpace.downloads.list", R"({"spaceId":"default-space"})").ok);
  EXPECT_EQ(Scope(), Windows({100}));
}

// Windows WR:1659, :1670 (kAny): bookmarks.list and add name the Space they
// resolved to while it has a Browser; Linux's default is the default Space.
TEST_F(AgentScopeTest, BookmarksListAndAddNameAnOpenSpace) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(Run("agentSpace.bookmarks.list", R"({"spaceId":"s2"})").ok);
  EXPECT_EQ(Scope(), Windows());  // s2 has no Browser.
  ASSERT_TRUE(Run("agentSpace.bookmarks.list", "{}").ok);
  EXPECT_EQ(Scope(), Windows({100}));
  OpenS2();
  ASSERT_TRUE(Run("agentSpace.bookmarks.add",
                  R"({"spaceId":"s2","url":"http://a/","title":"A"})")
                  .ok);
  EXPECT_EQ(Scope(), Windows({100, 400}));
}

// The named Space's Browser in EVERY normal Phi window, one that
// comes later too.
TEST_F(AgentScopeTest, ANamedSpaceCoversEveryPhiWindowThatShowsIt) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  SecondWindow();
  EXPECT_EQ(Scope(), Windows({100, 500}));
}

// An incognito window and an Incognito Space never; an Incognito
// Space cannot be named.
TEST_F(AgentScopeTest, IncognitoIsNeverInTheScope) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  framework_.IncognitoBrowser(250);
  host_.RunTasks();
  NewIncognitoSpace(first_, 100);
  Arrives(101);
  EXPECT_FALSE(ListTabs(incognito_space_test::kFirst).ok);
  EXPECT_EQ(Scope(), Windows({100}));
}

// The switch off takes the user's windows out; on again,
// the names count again without a new naming.
TEST_F(AgentScopeTest, TheSwitchTakesTheNamedWindowsOutAndBack) {
  StartWatched();
  Switch(true);
  AgentTaskRuns();
  ASSERT_TRUE(ListTabs("default-space").ok);
  ASSERT_EQ(Scope(), Windows({100, 300}));
  Switch(false);
  EXPECT_EQ(Scope(), Windows({300}));
  Switch(true);
  EXPECT_EQ(Scope(), Windows({100, 300}));
}

// A Browser of a named Space that goes away leaves the scope.
TEST_F(AgentScopeTest, AClosedBrowserLeavesTheScope) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  SecondWindow();
  ASSERT_EQ(Scope(), Windows({100, 500}));
  controller_.OnBrowserWindowClosing(500);
  host_.RunTasks();
  EXPECT_EQ(Scope(), Windows({100}));
}

// The deletion closes the Space's Browser in every
// Phi window (linux_shell_spaces.cc DeleteSpace, step 2); its close takes it
// out of the scope. A guard: the close event is AClosedBrowserLeavesTheScope's.
TEST_F(AgentScopeTest, ADeletedSpaceLeavesTheScope) {
  StartWatched();
  Switch(true);
  OpenS2();
  ASSERT_TRUE(ListTabs("s2").ok);
  ASSERT_EQ(Scope(), Windows({400}));
  controller_.DeleteSpaceForSettings("s2");
  host_.RunTasks();
  ASSERT_EQ(host_.forced_closes, std::vector<int64_t>({400}));
  controller_.OnBrowserWindowClosing(400);  // The framework's answer.
  host_.RunTasks();
  EXPECT_EQ(Scope(), Windows());
}

// An event that changes nothing in the scope tells the channel
// nothing (the Space strip's own changes are not the scope's).
TEST_F(AgentScopeTest, AnUnchangedScopeIsNotPublishedAgain) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  const size_t told = observer_.snapshots.size();
  ASSERT_TRUE(ListTabs("default-space").ok);  // Named already.
  OpenS2();                                   // Not named.
  Switch(true);                               // No change.
  EXPECT_EQ(observer_.snapshots.size(), told);
}

// The page list and attach follow the scope: a tab of a named Space,
// while the switch is on; not one of a Space never named.
TEST_F(AgentScopeTest, TheTargetsOfANamedSpaceAreVisible) {
  StartWatched();
  Switch(true);
  OpenS2();
  EXPECT_EQ(Visible({1, 41}), std::vector<bool>({false, false}));
  ASSERT_TRUE(ListTabs("default-space").ok);
  EXPECT_EQ(Visible({1, 41}), std::vector<bool>({true, false}));
  Switch(false);
  EXPECT_EQ(Visible({1, 41}), std::vector<bool>({false, false}));
}

// Windows TargetInScope (phi_control_dispatcher.cc:1320-1325,
// called before the handler at :1452-1457, "the same rule as /json/list and
// the CDP session open"): resolveTabIds and the two dialog verbs see the
// scope the page list sees. What the verb answers for target `tab`: the tab
// id or -1, and the dialog state's reply.
class TargetVerbsTest : public AgentScopeTest {
 protected:
  struct Answers {
    std::string resolved;
    bool state_ok = false;
    std::string state_reason;
    bool handled_ok = false;
    std::string handled_reason;
  };
  Answers Ask(int32_t tab, const std::string& capability = kCap) {
    const std::string target = "target-" + std::to_string(tab);
    Answers out;
    out.resolved = Run("agentSpace.resolveTabIds",
                       R"({"targetIds":[")" + target + "\"]}", 0, capability)
                       .fields_json;
    const AgentVerbResult state =
        Run("agentSpace.getJavaScriptDialogState",
            R"({"targetId":")" + target + "\"}", 0, capability);
    out.state_ok = state.ok;
    out.state_reason = state.reason;
    const AgentVerbResult handled =
        Run("agentSpace.handleJavaScriptDialog",
            R"({"targetId":")" + target + R"(","accept":true})", 0, capability);
    out.handled_ok = handled.ok;
    out.handled_reason = handled.reason;
    return out;
  }
  // Every verb reached the tab: its id, both dialog verbs answered.
  void ExpectReached(int32_t tab, const std::string& capability = kCap) {
    const Answers a = Ask(tab, capability);
    EXPECT_EQ(a.resolved, R"({"tabIds":[)" + std::to_string(tab) + "]}");
    EXPECT_TRUE(a.state_ok) << a.state_reason;
    EXPECT_TRUE(a.handled_ok) << a.handled_reason;
  }
  // Every verb answered as for a target that does not exist, and the
  // framework was never asked about it: nothing about it is revealed.
  void ExpectUnknown(int32_t tab, const std::string& capability = kCap) {
    browsers_.dialog_asked.clear();
    const Answers a = Ask(tab, capability);
    EXPECT_EQ(a.resolved, R"({"tabIds":[-1]})");
    EXPECT_FALSE(a.state_ok);
    EXPECT_EQ(a.state_reason, "unknown_target");
    EXPECT_FALSE(a.handled_ok);
    EXPECT_EQ(a.handled_reason, "unknown_target");
    EXPECT_TRUE(browsers_.dialog_asked.empty());
  }
};

// A tab of a named Space is reached; one of a Space never named is not.
TEST_F(TargetVerbsTest, ATabOfANamedSpaceIsReached) {
  StartWatched();
  Switch(true);
  OpenS2();
  ExpectUnknown(1);
  ASSERT_TRUE(ListTabs("default-space").ok);
  ExpectReached(1);
  ExpectUnknown(41);
}

// The switch off, a named Space's tab is as unknown; on
// again, reached without a new naming. A guard for the off half: true
// before the target verbs followed the scope.
TEST_F(TargetVerbsTest, TheSwitchOffHidesANamedSpacesTabsUntilItIsOnAgain) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  Switch(false);
  ExpectUnknown(1);
  Switch(true);
  ExpectReached(1);
}

// Any user tab while the switch is off and nothing named. A guard: true
// before the target verbs followed the scope.
TEST_F(TargetVerbsTest, NoUserTabWhileTheSwitchIsOff) {
  StartWatched();
  AgentTaskRuns();
  ExpectUnknown(1);
  ExpectReached(31);
}

// A standalone incognito window and an Incognito Space never, even
// beside a named Space. A guard: true before the target verbs followed the
// scope.
TEST_F(TargetVerbsTest, IncognitoTabsAreNeverReached) {
  StartWatched();
  Switch(true);
  ASSERT_TRUE(ListTabs("default-space").ok);
  tabs_.windows[250] = ThreeTabs();
  Renumber(250, 25);
  framework_.IncognitoBrowser(250);
  host_.RunTasks();
  NewIncognitoSpace(first_, 100);
  Arrives(101);
  Renumber(101, 11);
  EXPECT_FALSE(ListTabs(incognito_space_test::kFirst).ok);
  ExpectUnknown(25);
  ExpectUnknown(11);
  ExpectReached(1);
}

// Another agent's Space is never another capability's, whatever Spaces
// were named; the agent's own Space answers as before. A guard: true before
// the target verbs followed the scope. (Which capability a name counts for
// is not this test's.)
TEST_F(TargetVerbsTest, AnotherAgentsSpaceIsNeverReached) {
  StartWatched();
  Switch(true);
  AgentTaskRuns();
  AgentTaskRuns("capability-b", "t2", 600);
  ASSERT_TRUE(ListTabs("default-space").ok);
  ExpectReached(31);
  ExpectUnknown(61);
  ExpectReached(61, "capability-b");
  ExpectUnknown(31, "capability-b");
}

}  // namespace
}  // namespace phi_client
