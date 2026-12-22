// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An agent task's pip in its host window's Space strip and watching it:
// the Space list each window is sent, the badge, the press
// that presents the agent's Browser, the menus and the keys. Mac
// SpacesStripView.swift, SpaceManager.swift presents (:13729-13753),
// AgentSpaceManager.swift.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_drive_table.h"
#include "client/agent_page_theme.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_tasks.h"
#include "client/agent_verbs.h"
#include "client/json_write.h"
#include "client/overlay_port.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/shortcut_table.h"
#include "client/tab_state.h"
#include "client/test/fake_page_devtools.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using incognito_space_test::kAlt;
using incognito_space_test::kCtrl;
using incognito_space_test::kVk1;
using incognito_space_test::kVkLeft;
using incognito_space_test::kVkN;
using incognito_space_test::kVkRight;
using phi_framework::ShellId;
using phi_framework::WindowChangeReason;
using phi_framework::WindowKind;

constexpr uint32_t kShift = phi_framework::kShellKeyShift;
constexpr char kCap[] = "capability-a";
constexpr char kAgentSpace[] = "agentspace-1";

// The framework's part the agent tasks use: grants a request unless told
// to refuse.
class GrantingAgentBrowsers : public AgentBrowsers {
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
  uint64_t RequestAgentBrowser(const std::string&) override {
    return refuse ? 0 : next_token++;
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

  bool refuse = false;
  uint64_t next_token = 7000;
  std::vector<int64_t> closed;
};

class AgentPipTest : public IncognitoSpaceTest {
 protected:
  AgentPipTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
  }

  AgentTaskHost* tasks() { return controller_.agent_tasks(); }

  // A verb as the channel runs it on the UI thread; whether it answered ok
  // by the time the posted tasks ran. A create answers only once its
  // Browser came, after this returns: the answer lives in the fixture.
  bool Run(const char* type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    answers_.push_back(std::make_unique<bool>(false));
    bool* ok = answers_.back().get();
    tasks()->RunAgentVerb(
        principal, type, payload,
        [ok](const AgentVerbResult& result) { *ok = result.ok; });
    host_.RunTasks();
    return *ok;
  }
  static std::string Task(const char* id, const char* more = "") {
    return std::string("{\"taskId\":\"") + id + "\"" + more + "}";
  }
  // A task `id` whose Browser `window` came (with one tab).
  void TaskRuns(const char* id, int64_t window, const char* more = "") {
    Run("agentSpace.create", Task(id, more));
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = static_cast<int32_t>(window);
    tab.url = "file:///agent.html";
    tab.title = "agent page";
    tab.active = true;
    snapshot.items.push_back(tab);
    tabs_.windows[window] = snapshot;
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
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
  // The item of `space_id` in the last spaces slice of `shell` (compact,
  // sorted keys), "" for none.
  std::string ItemOf(ShellId shell, const std::string& space_id) {
    return SpaceItem(shell, space_id);
  }
  // The ids of the last spaces slice of `shell`, in order.
  std::vector<std::string> IdsOf(ShellId shell) { return SpaceIds(shell); }

  GrantingAgentBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
  std::vector<std::unique_ptr<bool>> answers_;
};

// --- The pip in the strip --------------------------------------------------

TEST_F(AgentPipTest, ThePipIsLastInTheHostWindowsListOnly) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  // The second window was used last: it hosts the task (Mac keySlot,
  // AgentSpaceManager.swift:792).
  TaskRuns("t1", 300);
  const std::vector<std::string> expected = {"default-space", "s2", "s3",
                                             kAgentSpace};
  EXPECT_EQ(expected, IdsOf(second));
  // Mac SpaceManager.swift:13740-13743: another window does not offer it.
  EXPECT_EQ(ItemOf(first, kAgentSpace), "");
}

TEST_F(AgentPipTest, ThePipIsTheRobotNamedByItsNumberWithAWorkingBadge) {
  Start();
  TaskRuns("t1", 300);
  // Mac AgentSpaceManager.swift:313-325, :711-718; SpacesStripView.swift:
  // 1353 (a running task: the green dot).
  EXPECT_TRUE(JsonEq(
      "{\"id\":\"agentspace-1\",\"name\":\"R1\",\"color\":\"#8E8E93\","
      "\"icon\":\"emoji:1F916\",\"theme\":\"\",\"profile\":\"Your Phi\","
      "\"profile_id\":\"Default\",\"kind\":\"agent\",\"badge\":\"working\"}",
      ItemOf(first_, kAgentSpace)));
}

// Mac SpacesStripView.swift:1377-1392: the pip of a known
// agent's live task also names the agent's image, the robot staying its icon.
TEST_F(AgentPipTest, ThePipOfAKnownAgentNamesItsImage) {
  Start();
  TaskRuns("t1", 300, ",\"agentName\":\"claude-code\"");
  const std::string item = ItemOf(first_, kAgentSpace);
  EXPECT_NE(std::string::npos, item.find("\"icon\":\"emoji:1F916\""));
  EXPECT_NE(std::string::npos, item.find("\"agent_image\":\"agent-claude\""))
      << item;
}

TEST_F(AgentPipTest, ThePipOfAnUnknownAgentNamesNoImage) {
  Start();
  TaskRuns("t1", 300, ",\"agentName\":\"verify\"");
  EXPECT_EQ(std::string::npos, ItemOf(first_, kAgentSpace).find("agent_image"));
}

// Mac pipIcon falls back to the stored icon with no live task
// (SpacesStripView.swift:1395-1401): a kept completed persistent task.
TEST_F(AgentPipTest, AKeptCompletedTasksPipNamesNoImage) {
  Start();
  TaskRuns("build-docs", 300,
           ",\"persistent\":true,\"agentName\":\"claude-code\"");
  ASSERT_TRUE(Run("agentSpace.complete", Task("build-docs")));
  EXPECT_EQ(std::string::npos, ItemOf(first_, kAgentSpace).find("agent_image"));
}

// Mac AppController+Menu.swift:2471-2494: the Spaces menus' entry of a known
// agent's Space draws the image.
TEST_F(AgentPipTest, TheSpacesSubmenusEntryNamesTheImage) {
  Start();
  TaskRuns("t1", 300, ",\"agentName\":\"claude-code\"");
  OpenAppMenu(first_);
  EXPECT_NE(std::string::npos,
            LastMenu(first_).find("\"agent_image\":\"agent-claude\""));
}

TEST_F(AgentPipTest, APersistentTaskIsNamedByItsTaskIdInTheSecondColour) {
  Start();
  TaskRuns("build-docs", 300, ",\"persistent\":true");
  const std::string item = ItemOf(first_, kAgentSpace);
  EXPECT_NE(std::string::npos, item.find("\"name\":\"build-docs\""));
  EXPECT_NE(std::string::npos, item.find("\"color\":\"#5856D6\""));
}

// It appears without the window's current Space changing (Mac
// makeDefaultActive: false, AgentSpaceManager.swift:719).
TEST_F(AgentPipTest, ItAppearsWithoutTheCurrentSpaceChanging) {
  Start();
  TaskRuns("t1", 300);
  EXPECT_NE("", ItemOf(first_, kAgentSpace));
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(100, host_.presented_instance(first_));
}

// --- The badge (Mac SpacesStripView.swift:1346-1353) -----------------------

TEST_F(AgentPipTest, AnIdleTaskHasTheGreyDot) {
  Start();
  TaskRuns("t1", 300);
  Run("agentSpace.setState", Task("t1", ",\"state\":\"idle\""));
  EXPECT_NE(std::string::npos,
            ItemOf(first_, kAgentSpace).find("\"badge\":\"idle\""));
  Run("agentSpace.setState", Task("t1", ",\"state\":\"running\""));
  EXPECT_NE(std::string::npos,
            ItemOf(first_, kAgentSpace).find("\"badge\":\"working\""));
}

// markError fails the task: the red mark, which a visit does not take away
// (Mac AgentSpaceManager.swift:1388-1394 sets status failed; :949-952 clears
// only the unseen flag; failed comes first).
TEST_F(AgentPipTest, AnErrorIsRedAndStaysRedAfterAVisit) {
  Start();
  TaskRuns("t1", 300);
  Run("agentSpace.markError", Task("t1", ",\"message\":\"boom\""));
  EXPECT_NE(std::string::npos,
            ItemOf(first_, kAgentSpace).find("\"badge\":\"error\""));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_NE(std::string::npos,
            ItemOf(first_, kAgentSpace).find("\"badge\":\"error\""));
}

// A kept task that completed: the check until the user has seen it, then no
// badge.
TEST_F(AgentPipTest, ACompletedTaskHasTheCheckUntilItIsVisited) {
  Start();
  TaskRuns("t1", 300, ",\"persistent\":true");
  Run("agentSpace.complete", Task("t1", ",\"keep\":true"));
  EXPECT_NE(std::string::npos,
            ItemOf(first_, kAgentSpace).find("\"badge\":\"completed\""));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  const std::string item = ItemOf(first_, kAgentSpace);
  EXPECT_NE("", item);
  EXPECT_EQ(std::string::npos, item.find("\"badge\""));
}

// A task whose Browser never came has no pip (Mac's pip has a live window
// behind it, SpaceManager.swift:13729-13743).
TEST_F(AgentPipTest, ARefusedCreateShowsNoPip) {
  Start();
  browsers_.refuse = true;
  EXPECT_FALSE(Run("agentSpace.create", Task("t1")));
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
  Run("agentSpace.create", Task("t2"));
  EXPECT_EQ(std::vector<std::string>({"default-space", "s2", "s3"}),
            IdsOf(first_));
}

TEST_F(AgentPipTest, ThePipGoesWithItsTask) {
  Start();
  TaskRuns("t1", 300);
  Run("agentSpace.complete", Task("t1"));
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
}

// --- Watching ---------------------------------------------------------------

// A press presents the agent's Browser in its host window: its tabs in the
// sidebar, no pinned grid and no bookmarks (Mac BrowserState.swift:896-905);
// the pip is the current item.
TEST_F(AgentPipTest, APressPresentsTheAgentsBrowser) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_EQ(300, host_.presented_instance(first_));
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  EXPECT_EQ(0, host_.dead_id_calls + host_.bad_instance_calls);
}

// A user's Space hides it again; the agent's Browser stays (it is driven
// all along), and the window's Space before is the user's, never it.
TEST_F(AgentPipTest, AUsersSpaceHidesItAgain) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_EQ(100, host_.presented_instance(first_));
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_NE("", ItemOf(first_, kAgentSpace));
  OpenAppMenu(first_);
  EXPECT_TRUE(HasItem(LastMenu(first_), "app_history_closed"));
}

// The task ends while it is shown: the window goes back to the Space it
// showed before (Mac SpaceManager.swift:7126-7127), never closes.
TEST_F(AgentPipTest, ItsTaskEndingWhileShownGoesBackToTheSpaceBefore) {
  Start();
  Page(first_, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  Arrives(150);
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Run("agentSpace.complete", Task("t1"));
  ASSERT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ("s2", CurrentOf(first_));
  EXPECT_EQ(150, host_.presented_instance(first_));
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
}

// Its Browser closing by itself while shown (its last tab closed): the same.
TEST_F(AgentPipTest, ItsBrowserClosingWhileShownGoesBackToo) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(100, host_.presented_instance(first_));
}

// Nothing of it is stored: it is never the last active Space.
TEST_F(AgentPipTest, ItIsNeverSavedAsTheLastActiveSpace) {
  Start();
  TaskRuns("t1", 300);
  source_.saved.clear();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Page(first_, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  EXPECT_EQ(std::vector<std::string>{"s2"}, source_.saved);
}

// Another window cannot switch to it (Mac presents, SpaceManager.swift:
// 13740-13743; the surfacing in the host is tested apart).
TEST_F(AgentPipTest, AnotherWindowCannotSwitchToIt) {
  Start();
  const ShellId second = SecondWindow(200);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  TaskRuns("t1", 300);
  Page(second,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_EQ(200, host_.presented_instance(second));
  EXPECT_NE(kAgentSpace, CurrentOf(second));
}

// --- Keys (Mac CommandDispatcher.swift:347-374: the window's own list) -----

TEST_F(AgentPipTest, CtrlNumberAndNextReachItInItsHostWindowOnly) {
  Start();
  const ShellId second = SecondWindow(200);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  TaskRuns("t1", 300);
  Key(first_, 100, kVk1 + 3, kCtrl);  // Ctrl+4: the fourth item.
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  EXPECT_EQ(300, host_.presented_instance(first_));
  Key(first_, 300, kVkRight, kCtrl | kAlt);  // Wraps to the first.
  EXPECT_EQ("default-space", CurrentOf(first_));
  Key(first_, 100, kVkLeft, kCtrl | kAlt);  // Back to the last: it.
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  // The other window has three Spaces: Ctrl+4 does nothing there.
  const std::string before = CurrentOf(second);
  Key(second, 200, kVk1 + 3, kCtrl);
  EXPECT_EQ(before, CurrentOf(second));
}

// The window's own commands act on the agent's Browser while it is shown
// (Mac blocks them while the agent controls, which the lock tests cover).
TEST_F(AgentPipTest, CtrlTInTheShownAgentSpaceDoesNothing) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  commands_.calls.clear();
  Key(first_, 300, 'T', kCtrl);
  EXPECT_TRUE(commands_.calls.empty());
}

// Mac SpaceSessionController+Actions.swift:11-19, Tab.swift:
// 766-775): "+ New Tab" and Ctrl+W do nothing in the watched agent Space;
// a press on a tab row selects it (SidebarTabListViewController.swift:
// 4293-4296 has no lock).
TEST_F(AgentPipTest, OnlyATabRowPressActsOnTheShownAgentBrowser) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  commands_.calls.clear();
  Page(first_, "{\"v\":1,\"type\":\"tab_new\"}");
  EXPECT_TRUE(commands_.calls.empty());
  tabs_.calls.clear();
  Page(first_, "{\"v\":1,\"type\":\"tab_select\",\"id\":300}");
  EXPECT_EQ(1, tabs_.CountCalls("activate 300 300"));
  commands_.calls.clear();
  tabs_.calls.clear();
  Key(first_, 300, 'W', kCtrl);
  Page(first_, "{\"v\":1,\"type\":\"tab_close\",\"id\":300}");
  EXPECT_EQ(0, tabs_.CountCalls("close 300 300"));
  EXPECT_TRUE(commands_.calls.empty());
}

// The double click is the close button's request, so
// the watched agent Space refuses it too (Mac Tab.swift:764 on).
TEST_F(AgentPipTest, ADoubleClickDoesNotCloseTheAgentsTab) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  controller_.SetDoubleClickClosesTabs(true);
  tabs_.calls.clear();
  Page(first_,
       "{\"v\":1,\"type\":\"tab_double_click\",\"id\":300,\"ctrl\":false,"
       "\"shift\":false,\"alt\":false,\"meta\":false}");
  EXPECT_EQ(0, tabs_.CountCalls("close 300 300"));
}

// Quitting while it is shown: its Browser closing switches nothing (a switch
// would ask for a Browser and save the last Space mid-quit, as the
// Incognito Space's path guards, linux_shell_controller.cc
// OnBrowserWindowClosing).
TEST_F(AgentPipTest, QuittingWhileItIsShownSwitchesNothing) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  source_.saved.clear();
  const size_t requests = instances_.requested_profiles.size();
  controller_.RequestQuit();
  host_.KillWindow(100);
  controller_.OnBrowserWindowClosing(100);
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_TRUE(source_.saved.empty());
  EXPECT_EQ(requests, instances_.requested_profiles.size());
}

// --- Menus ------------------------------------------------------------------

// Mac AppController+Menu.swift:2343-2352: Rename, Change Icon, Edit Theme,
// Change Profile and Delete are off while the agent controls its Space. The
// tab area's menu is off as a whole (SidebarTabListViewController.swift:
// 5513-5518, :5538-5547), New Space too.
TEST_F(AgentPipTest, TheCurrentSpaceRowsAreOffWhileItIsShown) {
  Start();
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  OpenAreaMenu(first_);
  const std::string area = LastMenu(first_);
  for (const char* row :
       {"new_space", "rename_space", "change_icon", "edit_theme",
        "delete_space", "change_profile:Default"}) {
    EXPECT_EQ(RowEnabled(area, row), std::optional<bool>(false)) << row;
  }
  OpenAppMenu(first_);
  const std::string app = LastMenu(first_);
  for (const char* row : {"rename_space", "change_icon", "edit_theme",
                          "delete_space", "change_profile:Default"}) {
    EXPECT_EQ(RowEnabled(app, row), std::optional<bool>(false)) << row;
  }
}

// Mac AppController+Menu.swift:2706-2712: the Spaces submenu of the host
// window lists it; another window's does not.
TEST_F(AgentPipTest, TheHostWindowsSpacesSubmenuListsIt) {
  Start();
  const ShellId second = SecondWindow(200);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  TaskRuns("t1", 300);
  OpenAppMenu(first_);
  EXPECT_TRUE(HasItem(LastMenu(first_), "space:agentspace-1"));
  OpenAppMenu(second);
  EXPECT_FALSE(HasItem(LastMenu(second), "space:agentspace-1"));
}

// Tab+Sidebar.swift:921-926: Move to Space offers it in the host window.
TEST_F(AgentPipTest, MoveToSpaceOffersItInTheHostWindow) {
  Start();
  TaskRuns("t1", 300);
  Page(first_, "{\"v\":1,\"type\":\"tab_menu\",\"id\":2,\"x\":10,\"y\":10}");
  EXPECT_TRUE(HasItem(LastMenu(first_), "move:agentspace-1"));
}

// A tab moved there goes as Move to Space goes (same profile: the tab
// moves, SpaceManager.swift:6000-6041), into the agent's Browser, and the
// window shows the agent Space.
TEST_F(AgentPipTest, MovingATabThereMovesItIntoTheAgentsBrowser) {
  Start();
  TaskRuns("t1", 300);
  Page(first_, "{\"v\":1,\"type\":\"tab_menu\",\"id\":2,\"x\":10,\"y\":10}");
  ChooseIn(first_, "move:agentspace-1");
  EXPECT_EQ(1, tabs_.CountCalls("move 100 2 300"));
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  EXPECT_EQ(300, host_.presented_instance(first_));
}

// --- The fog and the lock ---------------------------------------------------

class AgentFogTest : public AgentPipTest {
 protected:
  // The page reports its content area (the fog needs one).
  void Laid(ShellId shell) {
    Page(shell,
         "{\"v\":1,\"type\":\"content_rect\",\"x\":260,\"y\":0,\"width\":"
         "1020,\"height\":800}");
  }
  // A watched agent task: Browser 300 of task t1, shown in the first window.
  void Watch() {
    Start();
    Laid(first_);
    TaskRuns("t1", 300);
    Page(first_,
         "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  }
  // Whether the overlay page of `shell` was last told the fog is there.
  bool FogShown(ShellId shell) {
    uint32_t fog_id = 0;
    for (const auto& post : port_.posts) {
      if (post.shell != shell) {
        continue;
      }
      const std::string& json = post.json;
      if (json.find("\"kind\":\"fog\"") != std::string::npos) {
        fog_id = OverlayId(json);
      } else if (fog_id != 0 && IsOverlayClose(json, fog_id)) {
        fog_id = 0;
      }
    }
    return fog_id != 0;
  }
  bool Handled(int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(first_, 300, vk, modifiers, &handled);
    host_.RunTasks();
    return handled;
  }
};

// Mac EdgeFogOverlayView.swift:9-17: the fog is over the page of the agent
// Space while the agent drives it; the user's Space has none.
TEST_F(AgentFogTest, TheFogIsOverTheWatchedAgentSpaceOnly) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  EXPECT_FALSE(FogShown(first_));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_TRUE(FogShown(first_));
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{260, 0, 1020, 800}}));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_FALSE(FogShown(first_));
}

// A drive table holding the agent's own
// tab changes nothing of the agent Space's fog and pill (Mac WCV:4157-4165:
// a Space with a task never takes the user-tab path).
class NoClockPort : public AgentDriveTablePort {
 public:
  void SetUserReclaimedTabs(const std::vector<int32_t>&) override {}
  bool PostDelayed(int, std::function<void()>) override { return true; }
  int64_t NowMs() override { return 1; }
  void Log(const std::string&) override {}
};

TEST_F(AgentFogTest, AUserTabDriveLeavesTheAgentSpaceAsItWas) {
  NoClockPort drive_port;
  AgentDriveTable drives(drive_port);
  controller_.SetAgentDrives(&drives);
  Watch();
  drives.OnDrove(300, 300, 9);
  host_.RunTasks();
  ASSERT_TRUE(FogShown(first_));
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{260, 0, 1020, 800}}));
  EXPECT_TRUE(port_.shows.back().focus);
  for (const auto& post : port_.posts) {
    EXPECT_EQ(post.json.find("An agent is using this tab"), std::string::npos)
        << post.json;
  }
  // The agent Space's row badge follows the task's ownership, not the
  // table (AgentRowBadgeTest).
  controller_.SetAgentDrives(nullptr);
}

TEST_F(AgentFogTest, TheFogGoesWhenTheTaskEnds) {
  Watch();
  ASSERT_TRUE(FogShown(first_));
  Run("agentSpace.complete", Task("t1"));
  EXPECT_FALSE(FogShown(first_));
}

TEST_F(AgentFogTest, AnotherWindowHasNoFog) {
  Start();
  const ShellId second = SecondWindow(200);
  Laid(second);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  Laid(first_);
  TaskRuns("t1", 300);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_TRUE(FogShown(first_));
  EXPECT_FALSE(FogShown(second));
}

// The report's leak A: the fog is shown with the keyboard and the agent's
// page is never given it (the shell keeps it from a presented instance
// while the overlay holds it).
TEST_F(AgentFogTest, TheAgentsPageIsNotGivenTheKeyboard) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  host_.focus_log.clear();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  ASSERT_TRUE(FogShown(first_));
  EXPECT_TRUE(port_.shows.back().focus);
  for (const std::string& entry : host_.focus_log) {
    EXPECT_NE("instance", entry);
  }
}

// Mac CommandDispatcher.swift:53-58, :434-440: every other shortcut is
// swallowed; Chromium's own (Ctrl+F) too.
TEST_F(AgentFogTest, TheSpacesTabAndPageShortcutsAreTakenAndDoNothing) {
  Watch();
  commands_.calls.clear();
  tabs_.calls.clear();
  port_.posts.clear();
  const size_t page_posts = host_.posts.size();
  const std::pair<int32_t, uint32_t> keys[] = {
      {'T', kCtrl},
      {'W', kCtrl},
      {'T', kCtrl | kShift},
      {'L', kCtrl},
      {'R', kCtrl},
      {0x74, 0},
      {'J', kCtrl},
      {'H', kCtrl},
      {'D', kCtrl},
      {kVkLeft, kAlt},
      {kVkRight, kAlt},
      {0x7B, 0},
      {'I', kCtrl | kShift},
      {0x09, kCtrl},
      {'F', kCtrl},
      {'P', kCtrl},
      // Chromium's zoom chords (Ctrl+=, Ctrl+-, Ctrl+0).
      {0xBB, kCtrl},
      {0xBD, kCtrl},
      {'0', kCtrl},
  };
  for (const auto& [vk, modifiers] : keys) {
    EXPECT_TRUE(Handled(vk, modifiers)) << vk << " " << modifiers;
  }
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(tabs_.calls.empty());
  for (const auto& post : port_.posts) {
    EXPECT_EQ(std::string::npos, post.json.find("\"type\":\"open\""))
        << post.json;
  }
  for (size_t i = page_posts; i < host_.posts.size(); ++i) {
    EXPECT_EQ(std::string::npos, host_.posts[i].json.find("focus_address_bar"));
  }
}

// Copy URL stays swallowed under the lock (Mac CommandDispatcher.swift:
// 461-467), a key given to it too: nothing reaches the shell page.
TEST_F(AgentFogTest, CopyUrlKeyIsSwallowedWhileAnAgentHoldsTheWindow) {
  Watch();
  controller_.SetShortcutOverrides(
      {{kCommandIdCopyUrl,
        {ShortcutOverride::Kind::kCustom, {'Y', kCtrl | kAlt}}}});
  const size_t page_posts = host_.posts.size();
  EXPECT_TRUE(Handled('Y', kCtrl | kAlt));
  host_.RunTasks();
  for (size_t i = page_posts; i < host_.posts.size(); ++i) {
    EXPECT_EQ(std::string::npos, host_.posts[i].json.find("copy_url"));
  }
}

TEST_F(AgentFogTest, CtrlNumberStillLeavesTheAgentSpace) {
  Watch();
  Key(first_, 300, kVk1, kCtrl);
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_FALSE(FogShown(first_));
}

TEST_F(AgentFogTest, NewWindowStillActs) {
  Watch();
  commands_.calls.clear();
  Key(first_, 300, kVkN, kCtrl);
  EXPECT_FALSE(commands_.calls.empty());
}

// The address field and the content focus: nothing reaches the agent's page.
TEST_F(AgentFogTest, TheAddressFieldDoesNotOpenAndTheKeyboardStays) {
  Watch();
  port_.posts.clear();
  host_.focus_log.clear();
  Page(first_,
       "{\"v\":1,\"type\":\"address_panel\",\"text\":\"\",\"x\":10,\"y\":10,"
       "\"width\":200}");
  Page(first_, "{\"v\":1,\"type\":\"focus_content\"}");
  for (const auto& post : port_.posts) {
    EXPECT_EQ(std::string::npos, post.json.find("\"kind\":\"input\""));
  }
  for (const std::string& entry : host_.focus_log) {
    EXPECT_NE("instance", entry);
  }
}

// MENU :3588-3597: New Tab and the Tab, Bookmarks and History menus grey;
// New Space and the Spaces stay (:2718-2719); the window's own rows stay.
TEST_F(AgentFogTest, TheAppMenuGreysTheSpacesTabAndPageRows) {
  Watch();
  OpenAppMenu(first_);
  const std::string app = LastMenu(first_);
  for (const char* off : {"app_new_tab", "app_reopen_tab", "app_downloads",
                          "app_print", "app_find", "app_zoom_in"}) {
    EXPECT_EQ(RowEnabled(app, off), std::optional<bool>(false)) << off;
  }
  for (const char* on : {"app_new_window", "app_settings", "app_quit",
                         "space:default-space", "new_space"}) {
    EXPECT_EQ(RowEnabled(app, on), std::optional<bool>(true)) << on;
  }
}

// The backstop: the greyed Downloads row chosen all the same does nothing
// (Mac CommandDispatcher.swift:129-135).
TEST_F(AgentFogTest, ChoosingTheLockedDownloadsRowDoesNothing) {
  Watch();
  OpenAppMenu(first_);
  tabs_.calls.clear();
  commands_.calls.clear();
  ChooseIn(first_, "app_downloads");
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(0, tabs_.CountCalls("activate"));
  EXPECT_EQ(0, tabs_.CountCalls("open"));
}

// SidebarTabListViewController.swift:5539-5547: a tab's menu opens with
// every row off; :5513-5518: the tab area's menu too.
TEST_F(AgentFogTest, ATabsMenuAndTheAreaMenuAreAllOff) {
  Watch();
  Page(first_, "{\"v\":1,\"type\":\"tab_menu\",\"id\":300,\"x\":10,\"y\":10}");
  const std::string tab = LastMenu(first_);
  ASSERT_FALSE(tab.empty());
  for (const char* row : {"pin", "duplicate", "copy_link", "close"}) {
    EXPECT_NE(RowEnabled(tab, row), std::optional<bool>(true)) << row;
  }
  EXPECT_EQ(RowEnabled(tab, "close"), std::optional<bool>(false));
  OpenAreaMenu(first_);
  const std::string area = LastMenu(first_);
  EXPECT_EQ(RowEnabled(area, "new_tab"), std::optional<bool>(false));
  EXPECT_EQ(RowEnabled(area, "new_space"), std::optional<bool>(false));
}

// "Split with New Tab" is locked as the other split commands are.
// Mac: it is a Tab menu row, grey while the agent controls
// (AppController+Menu.swift:3592-3598), its key swallowed (CD :434-440).
TEST_F(AgentFogTest, SplitWithNewTabIsLocked) {
  Watch();
  tabs_.calls.clear();
  EXPECT_TRUE(Handled(0xDC, kCtrl | phi_framework::kShellKeyShift));
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
  EXPECT_EQ(tabs_.CountCalls("split"), 0);
  OpenAppMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "app_split_with_new_tab"),
            std::optional<bool>(false));
}

// The agent's lock lets the quit chord through
// (AgentLockAllows, as Mac's CommandDispatcher lets Quit through), and it
// asks there as anywhere; the chord again quits.
TEST_F(AgentFogTest, TheQuitChordAsksUnderTheLockToo) {
  Watch();
  EXPECT_TRUE(Handled('Q', kCtrl));
  EXPECT_EQ(host_.quit_requests, 0);
  int dialogs = 0;
  for (const auto& post : port_.posts) {
    dialogs += post.shell == first_ &&
               post.json.find("\"kind\":\"dialog\"") != std::string::npos &&
               post.json.find("quit Phi?") != std::string::npos;
  }
  EXPECT_EQ(dialogs, 1);
  EXPECT_TRUE(Handled('Q', kCtrl));
  EXPECT_EQ(host_.quit_requests, 1);
}

// The user's own Space is not locked: Ctrl+T acts there as ever.
TEST_F(AgentFogTest, TheUsersSpaceIsNotLocked) {
  Watch();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  commands_.calls.clear();
  Key(first_, 100, 'T', kCtrl);
  EXPECT_EQ(std::vector<std::string>{"new_tab 100 ''"}, commands_.calls);
}

// --- The pill ----------------------------------------------------------------

class WatchedPillTest : public AgentFogTest {
 protected:
  // The last pill the overlay page of `shell` was told of, "" when it was
  // closed since or never told.
  std::string PillOf(ShellId shell) {
    std::string pill;
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.shell != shell) {
        continue;
      }
      const std::string& json = post.json;
      if (json.find("\"kind\":\"agent_pill\"") != std::string::npos) {
        pill = json;
        id = OverlayId(json);
      } else if (id != 0 && IsOverlayClose(json, id)) {
        pill.clear();
        id = 0;
      }
    }
    return pill;
  }
  // A real press of the pill's button, as the overlay page reports it.
  void Press(const char* button) {
    const std::string pill = PillOf(first_);
    ASSERT_FALSE(pill.empty());
    const std::string id = std::to_string(OverlayId(pill));
    const std::string json = "{\"v\":1,\"type\":\"button\",\"id\":" + id +
                             ",\"button\":\"" + button + "\"}";
    controller_.OnOverlayMessage(first_, json.c_str());
    // The press, then what it posts (a Space switch away from it).
    host_.RunTasks();
    host_.RunTasks();
  }
  bool Has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
  }
};

// Mac AgentSpaceOverlayView.update (PILL :569-619): the agent's label (no
// agentName: "Code agent", ASM :204-207) and mark, the caption, the one
// button while the agent holds control.
TEST_F(WatchedPillTest, TheWatchedAgentSpaceHasThePill) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  EXPECT_EQ("", PillOf(first_));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  const std::string pill = PillOf(first_);
  EXPECT_TRUE(OverlayHas(pill, R"({"name":"Code agent","mark":"terminal"})"))
      << pill;
  EXPECT_TRUE(Has(pill, "\"caption\":\"Agent is working\xE2\x80\xA6\""))
      << pill;
  EXPECT_TRUE(OverlayHas(pill, R"({"error":false,"user":false})")) << pill;
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_EQ("", PillOf(first_));
}

// Mac takeControl (AgentSpaceManager.swift:963-984): the fog goes, the
// framework is told, the pill shows Hand back and Finish, and the window's
// commands act again (CommandDispatcher.swift:88-94 locks only while the
// agent holds control).
TEST_F(WatchedPillTest, TakeControlGivesThePageToTheUser) {
  Watch();
  ASSERT_TRUE(FogShown(first_));
  browsers_.modes.clear();
  Press("take_control");
  EXPECT_FALSE(FogShown(first_));
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, false}}),
            browsers_.modes);
  const std::string pill = PillOf(first_);
  EXPECT_TRUE(Has(pill, R"("caption":"Agent paused")")) << pill;
  EXPECT_TRUE(Has(pill, R"("user":true)")) << pill;
  EXPECT_FALSE(port_.shows.back().focus);
  commands_.calls.clear();
  Key(first_, 300, 'T', kCtrl);
  EXPECT_EQ(std::vector<std::string>{"new_tab 300 ''"}, commands_.calls);
}

// "Open new tabs" at the top changes nothing in an
// agent Space: the tab is opened as ever and not placed.
TEST_F(WatchedPillTest, AtTheTopCtrlTInTheAgentSpaceIsNotPlaced) {
  Watch();
  Press("take_control");
  controller_.SetNewTabsAtTop(true);
  commands_.calls.clear();
  tabs_.calls.clear();
  Key(first_, 300, 'T', kCtrl);
  EXPECT_EQ(std::vector<std::string>{"new_tab 300 ''"}, commands_.calls);
  EXPECT_EQ(tabs_.CountCalls("open "), 0);
  EXPECT_EQ(tabs_.CountCalls("place "), 0);
}

// Mac hideAgentAnimationOverlay then restoreFocusForCurrentTab
// (WebContentViewController.swift:4258-4268, :713-735): with the fog gone
// the page gets the keyboard; the overlay's hide alone gives it back to
// where it was when the fog took it (the shell page, after a press on the
// pip). A Space switch away from the agent Space is SelectSpace's.
TEST_F(WatchedPillTest, TakeControlGivesThePageTheKeyboard) {
  Watch();
  host_.focus_log.clear();
  Press("take_control");
  ASSERT_FALSE(host_.focus_log.empty());
  EXPECT_EQ("instance", host_.focus_log.back());
  host_.focus_log.clear();
  Press("hand_back");
  for (const std::string& entry : host_.focus_log) {
    EXPECT_NE("instance", entry);
  }
}

// Mac handBack (AgentSpaceManager.swift:1100-1125): all of it back.
TEST_F(WatchedPillTest, HandBackGivesItBackToTheAgent) {
  Watch();
  Press("take_control");
  browsers_.modes.clear();
  Press("hand_back");
  EXPECT_TRUE(FogShown(first_));
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, true}}),
            browsers_.modes);
  EXPECT_TRUE(Has(PillOf(first_), R"("user":false)"));
  EXPECT_TRUE(port_.shows.back().focus);
  commands_.calls.clear();
  Key(first_, 300, 'T', kCtrl);
  EXPECT_TRUE(commands_.calls.empty());
}

// Mac onFinish (WebContentViewController.swift:484-497) and taskDidComplete
// (AgentSpaceManager.swift:1404-1441): the task ends; the window goes back
// to the Space it showed before; its pip and pill go.
TEST_F(WatchedPillTest, FinishEndsTheTaskAndLeavesItsSpace) {
  Watch();
  Press("take_control");
  Press("finish");
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
  EXPECT_EQ("", PillOf(first_));
  EXPECT_FALSE(FogShown(first_));
}

// A kept persistent task (Windows CompleteTask ends the watch,
// phi_agent_space_manager.cc:489-492): the window leaves it too; its pip
// stays, completed, not driven, with no pill and no fog.
TEST_F(WatchedPillTest, FinishingAPersistentTaskKeepsItsPip) {
  Start();
  Laid(first_);
  TaskRuns("keep", 300, ",\"persistent\":true");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  ASSERT_FALSE(PillOf(first_).empty());
  browsers_.modes.clear();
  Press("finish");
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_NE("", ItemOf(first_, kAgentSpace));
  EXPECT_EQ((std::vector<std::pair<int64_t, bool>>{{300, false}}),
            browsers_.modes);
  // Shown again: neither a pill nor the fog nor the lock.
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_EQ("", PillOf(first_));
  EXPECT_FALSE(FogShown(first_));
}

// A task the agent handed over while nobody watched shows
// the user's pill and no fog when the user comes to look.
TEST_F(WatchedPillTest, AHiddenTaskHandedOverShowsTheUsersPill) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1")));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_TRUE(Has(PillOf(first_), R"("user":true)"));
  EXPECT_FALSE(FogShown(first_));
}

// PILL :590-596: a failed task's message, in red.
TEST_F(WatchedPillTest, AnErrorIsOnThePill) {
  Watch();
  ASSERT_TRUE(
      Run("agentSpace.markError", R"({"taskId":"t1","message":"no network"})"));
  const std::string pill = PillOf(first_);
  EXPECT_TRUE(Has(pill, "\"caption\":\"\xE2\x9A\xA0\xEF\xB8\x8E no network\""))
      << pill;
  EXPECT_TRUE(Has(pill, R"("error":true)")) << pill;
}

// --- The handoff card -----------------------------------------------------

class HandoffCardTest : public WatchedPillTest {
 protected:
  // The last card the overlay page of `shell` was told of, "" when it was
  // closed since or never told.
  std::string CardOf(ShellId shell) {
    std::string card;
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.shell != shell) {
        continue;
      }
      const std::string& json = post.json;
      if (json.find("\"kind\":\"handoff_card\"") != std::string::npos) {
        card = json;
        id = OverlayId(json);
      } else if (id != 0 && IsOverlayClose(json, id)) {
        card.clear();
        id = 0;
      }
    }
    return card;
  }
  // A real press of the card's button, as the overlay page reports it.
  void PressCard(const char* button) { PressCardIn(first_, button); }
  void PressCardIn(ShellId shell, const char* button) {
    const std::string card = CardOf(shell);
    ASSERT_FALSE(card.empty());
    const std::string id = std::to_string(OverlayId(card));
    const std::string json = "{\"v\":1,\"type\":\"button\",\"id\":" + id +
                             ",\"button\":\"" + button + "\"}";
    controller_.OnOverlayMessage(shell, json.c_str());
    host_.RunTasks();
    host_.RunTasks();
  }
  // The window becomes the active one, or stops being it (header rules 27,
  // 34).
  void Activate(ShellId shell) {
    controller_.OnShellActivated(shell);
    host_.RunTasks();
  }
  void Deactivate(ShellId shell) {
    controller_.OnShellDeactivated(shell);
    host_.RunTasks();
  }
  // A task whose Browser came, its Space not shown, its handoff pending.
  void Handoff(const char* task, int64_t window, const char* message) {
    TaskRuns(task, window);
    ASSERT_TRUE(Run(
        "agentSpace.handoff",
        Task(task, (std::string(",\"message\":\"") + message + "\"").c_str())));
  }
  void Select(const char* space) {
    Page(first_,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
  }
  bool UserHolds(const char* task) {
    return tasks_model().Find(task)->ownership == AgentOwnership::kUser;
  }
  const AgentTasks& tasks_model() {
    return static_cast<AgentSpacesUi*>(tasks())->tasks();
  }
};

// Mac presentHandoffPrompt (AgentSpaceManager.swift:1012-1081): the agent's
// words, in a card of the host window, which takes no keyboard.
TEST_F(HandoffCardTest, AHandoffShowsTheCardInTheHostWindow) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in to the shop");
  const std::string card = CardOf(first_);
  EXPECT_TRUE(Has(card, R"("body":"Sign in to the shop")")) << card;
  EXPECT_TRUE(OverlayHas(card, R"({"x":260,"y":0,"width":1020,"height":800})"))
      << card;
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_EQ("default-space", CurrentOf(first_));
}

TEST_F(HandoffCardTest, WithNoActiveWindowTheCardIsInTheHostWindow) {
  Start();
  Laid(first_);
  const ShellId second = SecondWindow(200);
  Laid(second);
  // The second window was used last: it hosts the task.
  Handoff("t1", 300, "Sign in");
  EXPECT_EQ("", CardOf(first_));
  EXPECT_NE("", CardOf(second));
}

// :1015-1018: an empty message gives Mac's default body.
TEST_F(HandoffCardTest, AnEmptyMessageShowsTheDefaultBody) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1")));
  EXPECT_TRUE(Has(CardOf(first_),
                  "to finish a step \xE2\x80\x94 for example, signing in."));
}

// The message is text whatever it holds (Windows cleans it, :24-60); the
// page draws it as text.
TEST_F(HandoffCardTest, TheMessageIsCleanedAndKeptAsText) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(
      Run("agentSpace.handoff",
          R"({"taskId":"t1","message":"\n\n<b>Sign</b>\n\n\nin \u0007now"})"));
  EXPECT_TRUE(OverlayHas(CardOf(first_), R"({"body":"<b>Sign</b>\nin now"})"))
      << CardOf(first_);
}

// :1041-1044: Later takes the card away and nothing else changes.
TEST_F(HandoffCardTest, LaterTakesTheCardAndChangesNothingElse) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  PressCard("later");
  EXPECT_EQ("", CardOf(first_));
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_TRUE(UserHolds("t1"));
}

// :1024-1039: Switch to Agent Space takes the card away, shows the agent
// Space, and brings the window forward.
TEST_F(HandoffCardTest, SwitchShowsTheAgentSpaceAndBringsTheWindowForward) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  host_.shows.clear();
  host_.last_activate = false;
  PressCard("switch");
  EXPECT_EQ("", CardOf(first_));
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  EXPECT_FALSE(host_.shows.empty());
  EXPECT_TRUE(host_.last_activate);
  EXPECT_TRUE(Has(PillOf(first_), R"("user":true)"));
  EXPECT_TRUE(UserHolds("t1"));
}

// :1085-1094, :1122, :1169, :1431, :1462: the card goes by itself with the
// reason for it.
TEST_F(HandoffCardTest, TheAgentsTakeoverTakesTheCard) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  ASSERT_NE("", CardOf(first_));
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1")));
  EXPECT_EQ("", CardOf(first_));
}

TEST_F(HandoffCardTest, TheTasksCompletionTakesTheCard) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  ASSERT_NE("", CardOf(first_));
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1")));
  EXPECT_EQ("", CardOf(first_));
}

TEST_F(HandoffCardTest, ATaskWhoseBrowserClosedTakesTheCard) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  ASSERT_NE("", CardOf(first_));
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ("", CardOf(first_));
}

// Hand back (:1122) is the pill's button, which only the Space itself has:
// the user is there then, and the card went with the entry.
TEST_F(HandoffCardTest, EnteringTheSpaceAnotherWayTakesTheCardForGood) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "Sign in");
  ASSERT_NE("", CardOf(first_));
  Select(kAgentSpace);
  EXPECT_EQ("", CardOf(first_));
  Select("default-space");
  EXPECT_EQ("", CardOf(first_));
}

// The user is in that Space and sees the pill change.
TEST_F(HandoffCardTest, AHandoffWhileTheSpaceIsShownHasNoCard) {
  Watch();
  Activate(first_);
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1", ",\"message\":\"x\"")));
  EXPECT_EQ("", CardOf(first_));
  EXPECT_TRUE(Has(PillOf(first_), R"("user":true)"));
  Select("default-space");
  EXPECT_EQ("", CardOf(first_));
}

// :1013, :1085-1094: one card at a time; a task's end takes only its own.
TEST_F(HandoffCardTest, ASecondTasksHandoffReplacesTheCard) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "first");
  Handoff("t2", 301, "second");
  EXPECT_TRUE(Has(CardOf(first_), R"("body":"second")")) << CardOf(first_);
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1")));
  EXPECT_TRUE(Has(CardOf(first_), R"("body":"second")"))
      << "the first task's end leaves the second's card";
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t2")));
  EXPECT_EQ("", CardOf(first_));
}

TEST_F(HandoffCardTest, TheSecondTasksEndDoesNotBringTheFirstsCardBack) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "first");
  Handoff("t2", 301, "second");
  ASSERT_TRUE(Run("agentSpace.complete", Task("t2")));
  EXPECT_EQ("", CardOf(first_));
}

// The agent hands off again after the user said Later: a new card.
TEST_F(HandoffCardTest, ANewHandoffAfterLaterShowsTheCardAgain) {
  Start();
  Laid(first_);
  Handoff("t1", 300, "first");
  PressCard("later");
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1", ",\"message\":\"again\"")));
  EXPECT_TRUE(Has(CardOf(first_), R"("body":"again")")) << CardOf(first_);
}

// A card shown while no Phi window is active asks the desktop
// for its window's attention until it goes (header rule 53). Mac asks when
// the prompt is shown, a no-op while Phi is active, and withdraws with it
// (AgentSpaceManager.swift:1073-1076, :1085-1090). No window is active in
// these tests unless one says so.
using Attention = std::vector<std::pair<ShellId, bool>>;

class HandoffAttentionTest : public HandoffCardTest {
 protected:
  Attention Ask(ShellId shell) {
    return {{shell, true}};
  }
  Attention AskThenWithdraw(ShellId shell) {
    return {{shell, true}, {shell, false}};
  }
  void StartWithCard() {
    Start();
    Laid(first_);
    Handoff("t1", 300, "Sign in");
  }
};

TEST_F(HandoffAttentionTest, ACardAsksForItsWindowsAttention) {
  StartWithCard();
  EXPECT_EQ(Ask(first_), host_.attention);
}

TEST_F(HandoffAttentionTest, TheSameCardIsNotAskedForAgain) {
  StartWithCard();
  ASSERT_TRUE(
      Run("agentSpace.markError", R"({"taskId":"t1","message":"no network"})"));
  TaskRuns("t2", 301);
  EXPECT_EQ(Ask(first_), host_.attention);
}

// :1026, :1043: both buttons take the prompt, and its request, away.
TEST_F(HandoffAttentionTest, LaterWithdraws) {
  StartWithCard();
  PressCard("later");
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

TEST_F(HandoffAttentionTest, SwitchWithdraws) {
  StartWithCard();
  PressCard("switch");
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// :1122, :1145.
TEST_F(HandoffAttentionTest, HandBackWithdraws) {
  StartWithCard();
  static_cast<AgentSpacesUi*>(tasks())->HandBack(kAgentSpace);
  host_.RunTasks();
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// :1169.
TEST_F(HandoffAttentionTest, TheAgentsTakeoverWithdraws) {
  StartWithCard();
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1")));
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// :1431.
TEST_F(HandoffAttentionTest, CompletionWithdraws) {
  StartWithCard();
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1")));
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// :1462: the task's Space goes with its Browser.
TEST_F(HandoffAttentionTest, ATaskThatGoesWithItsBrowserWithdraws) {
  StartWithCard();
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// The card goes when its Space is shown by another way.
TEST_F(HandoffAttentionTest, ShowingTheAgentSpaceWithdraws) {
  StartWithCard();
  Select(kAgentSpace);
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

// :1013: the newer prompt takes the older one's place, request and all.
TEST_F(HandoffAttentionTest, ANewerCardInTheSameWindowIsAskedForAnew) {
  StartWithCard();
  Handoff("t2", 301, "second");
  EXPECT_EQ((Attention{{first_, true}, {first_, false}, {first_, true}}),
            host_.attention);
}

TEST_F(HandoffAttentionTest, ANewerCardInAnotherWindowMovesTheRequest) {
  StartWithCard();
  const ShellId second = SecondWindow(200);
  Laid(second);
  Handoff("t2", 301, "second");
  EXPECT_EQ((Attention{{first_, true}, {first_, false}, {second, true}}),
            host_.attention);
}

// Header rule 53: a dead shell does nothing, so nothing is asked of it,
// then or when a later card comes.
TEST_F(HandoffAttentionTest, AClosedHostWindowIsNotCalled) {
  Start();
  Laid(first_);
  const ShellId second = SecondWindow(200);
  Laid(second);
  Handoff("t1", 300, "Sign in");
  ASSERT_EQ(Ask(second), host_.attention);
  controller_.OnShellClosed(second);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  Handoff("t2", 301, "next");
  EXPECT_EQ((Attention{{second, true}, {first_, true}}), host_.attention);
}

// Guards: no card, no call.
TEST_F(HandoffAttentionTest, ATaskWithoutAHandoffAsksForNothing) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  EXPECT_TRUE(host_.attention.empty());
}

TEST_F(HandoffAttentionTest, AHandoffInTheShownSpaceAsksForNothing) {
  Watch();
  Activate(first_);
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1")));
  EXPECT_TRUE(host_.attention.empty());
}

// The card is in the Phi window the user looks
// at (Mac places its prompt in the key window, AgentSpaceManager.swift:
// 1061-1070). The task here is hosted in the first window.
class HandoffWindowTest : public HandoffAttentionTest {
 protected:
  void TwoWindows() {
    Start();
    Laid(first_);
    second_ = SecondWindow(200);
    Laid(second_);
    Activate(first_);
    TaskRuns("t1", 300);
  }
  // The user goes to `shell`; 0: to another application.
  void LookAt(ShellId shell) {
    Deactivate(first_);
    Deactivate(second_);
    if (shell != 0) {
      Activate(shell);
    }
  }
  void HandsOff() {
    ASSERT_TRUE(
        Run("agentSpace.handoff", Task("t1", ",\"message\":\"Sign in\"")));
  }
  ShellId second_ = 0;
};

TEST_F(HandoffWindowTest, AnotherActiveWindowShowsTheCardAndNoRequest) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  EXPECT_NE("", CardOf(second_));
  EXPECT_EQ("", CardOf(first_));
  EXPECT_TRUE(host_.attention.empty());
}

TEST_F(HandoffWindowTest, TheActiveHostShowsTheCardAndNoRequest) {
  TwoWindows();
  HandsOff();
  EXPECT_NE("", CardOf(first_));
  EXPECT_EQ("", CardOf(second_));
  EXPECT_TRUE(host_.attention.empty());
}

TEST_F(HandoffWindowTest, NoActiveWindowAsksForTheHostsAttention) {
  TwoWindows();
  LookAt(0);
  HandsOff();
  EXPECT_NE("", CardOf(first_));
  EXPECT_EQ(Ask(first_), host_.attention);
  PressCard("later");
  EXPECT_EQ(AskThenWithdraw(first_), host_.attention);
}

TEST_F(HandoffWindowTest, TheCardDoesNotFollowALaterActivation) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  LookAt(first_);
  ASSERT_TRUE(
      Run("agentSpace.markError", R"({"taskId":"t1","message":"no network"})"));
  EXPECT_NE("", CardOf(second_));
  EXPECT_EQ("", CardOf(first_));
}

// :1026-1037: the Space is shown in its host window, which comes forward.
TEST_F(HandoffWindowTest, SwitchFromAnotherWindowShowsTheSpaceInTheHost) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  host_.shows.clear();
  host_.last_activate = false;
  PressCardIn(second_, "switch");
  EXPECT_EQ("", CardOf(second_));
  EXPECT_EQ(kAgentSpace, CurrentOf(first_));
  EXPECT_EQ("default-space", CurrentOf(second_));
  ASSERT_FALSE(host_.shows.empty());
  EXPECT_EQ(first_, host_.shows.back());
  EXPECT_TRUE(host_.last_activate);
}

TEST_F(HandoffWindowTest, LaterFromAnotherWindowOnlyTakesTheCard) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  PressCardIn(second_, "later");
  EXPECT_EQ("", CardOf(second_));
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_TRUE(UserHolds("t1"));
}

// The host shows the agent Space but the user looks elsewhere.
TEST_F(HandoffWindowTest, AShownSpaceHasItsCardInTheOtherActiveWindow) {
  TwoWindows();
  Select(kAgentSpace);
  LookAt(second_);
  HandsOff();
  EXPECT_NE("", CardOf(second_));
  EXPECT_TRUE(host_.attention.empty());
}

TEST_F(HandoffWindowTest, AShownSpaceAsksForAttentionWhenNothingIsActive) {
  TwoWindows();
  Select(kAgentSpace);
  LookAt(0);
  HandsOff();
  EXPECT_NE("", CardOf(first_));
  EXPECT_EQ(Ask(first_), host_.attention);
}

// Mac's panel stays when a window closes: the card is placed again by the
// rule of its appearance.
TEST_F(HandoffWindowTest, TheCardOfAClosedWindowMovesToTheActiveOne) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  controller_.OnShellClosed(second_);
  controller_.OnShellActivated(first_);
  host_.RunTasks();
  host_.RunTasks();
  EXPECT_NE("", CardOf(first_));
  EXPECT_TRUE(host_.attention.empty());
}

TEST_F(HandoffWindowTest, TheCardOfAClosedWindowGoesToTheHostAndAsks) {
  TwoWindows();
  LookAt(second_);
  HandsOff();
  controller_.OnShellClosed(second_);
  host_.RunTasks();
  host_.RunTasks();
  EXPECT_NE("", CardOf(first_));
  EXPECT_EQ(Ask(first_), host_.attention);
}

// The agent's cursor and input effects over the watched page:
// Mac AgentSpaceOverlayView.moveCursor (:642-685) and playEffect (:692-851),
// mounted by WebContentViewController (:4077-4090, :4165-4186).
class AgentCursorTest : public WatchedPillTest {
 protected:
  // The overlay messages of `type` posted to `shell` so far, in order.
  std::vector<std::string> Sent(ShellId shell, const char* type) {
    std::vector<std::string> sent;
    for (const auto& post : port_.posts) {
      if (post.shell == shell &&
          Has(post.json, (std::string("\"type\":\"") + type + "\"").c_str())) {
        sent.push_back(post.json);
      }
    }
    return sent;
  }
  bool Cursor(double x, double y) {
    return Run("agentSpace.cursor",
               "{\"taskId\":\"t1\",\"x\":" + std::to_string(x) +
                   ",\"y\":" + std::to_string(y) + "}");
  }
  bool Effect(const std::string& more) {
    return Run("agentSpace.effect", "{\"taskId\":\"t1\"," + more + "}");
  }
  void ShowAgentSpace() {
    Page(first_,
         "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  }
  // The index in port_.posts of the fog's open, -1 for none.
  int FogOpenAt() {
    for (size_t i = 0; i < port_.posts.size(); ++i) {
      if (Has(port_.posts[i].json, "\"kind\":\"fog\"")) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
};

TEST_F(AgentCursorTest, TheCursorIsDrawnWhereTheAgentSaysOverTheWatchedPage) {
  Watch();
  EXPECT_TRUE(Cursor(120.5, 40));
  const auto sent = Sent(first_, "agent_cursor");
  ASSERT_EQ(1u, sent.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_cursor","x":120.5,"y":40})", sent[0]));
  EXPECT_TRUE(Cursor(5, 6));
  EXPECT_EQ(2u, Sent(first_, "agent_cursor").size());
}

// Nothing is drawn, kept or queued for a task nobody
// watches; the last point is kept (Mac cursorBySpaceId) and is there when the
// user comes to look.
TEST_F(AgentCursorTest, ATaskNotShownDrawsNothingAndKeepsTheLastPoint) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  EXPECT_TRUE(Cursor(10, 20));
  EXPECT_TRUE(Cursor(30, 40));
  EXPECT_TRUE(Effect(R"("kind":"click")"));
  EXPECT_TRUE(Sent(first_, "agent_cursor").empty());
  EXPECT_TRUE(Sent(first_, "agent_effect").empty());
  ShowAgentSpace();
  const auto sent = Sent(first_, "agent_cursor");
  ASSERT_EQ(1u, sent.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_cursor","x":30,"y":40})", sent[0]));
  // After the fog's open, so that the page has a fog to draw it in.
  size_t cursor_at = 0;
  for (size_t i = 0; i < port_.posts.size(); ++i) {
    if (Has(port_.posts[i].json, "agent_cursor")) {
      cursor_at = i;
    }
  }
  ASSERT_GE(FogOpenAt(), 0);
  EXPECT_GT(cursor_at, static_cast<size_t>(FogOpenAt()));
  // No effect was queued for the user to see now.
  EXPECT_TRUE(Sent(first_, "agent_effect").empty());
}

TEST_F(AgentCursorTest, AWatchedTaskWithNoPointYetDrawsNoCursor) {
  Watch();
  EXPECT_TRUE(Sent(first_, "agent_cursor").empty());
}

// PILL :642-650: hidden while the user holds control; the point survives and
// the cursor is where it was on hand-back.
TEST_F(AgentCursorTest, WhileTheUserHoldsControlNothingIsDrawn) {
  Watch();
  ASSERT_TRUE(Cursor(50, 60));
  ASSERT_EQ(1u, Sent(first_, "agent_cursor").size());
  Press("take_control");
  EXPECT_TRUE(Cursor(70, 80));
  EXPECT_TRUE(Effect(R"("kind":"click","x":1,"y":2)"));
  EXPECT_EQ(1u, Sent(first_, "agent_cursor").size());
  EXPECT_TRUE(Sent(first_, "agent_effect").empty());
  Press("hand_back");
  const auto sent = Sent(first_, "agent_cursor");
  ASSERT_EQ(2u, sent.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_cursor","x":70,"y":80})", sent[1]));
}

TEST_F(AgentCursorTest, TheUsersOwnSpaceGetsNothing) {
  Watch();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_TRUE(Cursor(1, 2));
  EXPECT_TRUE(Effect(R"("kind":"type")"));
  EXPECT_TRUE(Sent(first_, "agent_cursor").empty());
  EXPECT_TRUE(Sent(first_, "agent_effect").empty());
}

// Mac WebContentViewController.playAgentSpaceEffect (:4176-4186): an effect
// without a point is drawn at the task's cursor, and with neither nothing.
TEST_F(AgentCursorTest, AnEffectIsDrawnAtItsPointOrTheCursor) {
  Watch();
  EXPECT_TRUE(Effect(R"("kind":"click")"));
  EXPECT_TRUE(Sent(first_, "agent_effect").empty());
  ASSERT_TRUE(Cursor(11, 22));
  EXPECT_TRUE(Effect(R"("kind":"click")"));
  EXPECT_TRUE(Effect(R"("kind":"click","x":3.5,"y":4)"));
  const auto sent = Sent(first_, "agent_effect");
  ASSERT_EQ(2u, sent.size());
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_effect","kind":"click","x":11,"y":22})",
             sent[0]));
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_effect","kind":"click","x":3.5,"y":4})",
             sent[1]));
}

TEST_F(AgentCursorTest, ATypeEffectCarriesItsFieldAndAScrollItsDirection) {
  Watch();
  ASSERT_TRUE(Cursor(100, 200));
  EXPECT_TRUE(Effect(R"("kind":"type","w":300,"h":28)"));
  EXPECT_TRUE(Effect(R"("kind":"scroll","dy":-120)"));
  EXPECT_TRUE(Effect(R"("kind":"scroll")"));
  const auto sent = Sent(first_, "agent_effect");
  ASSERT_EQ(3u, sent.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"agent_effect","kind":"type","x":100,"y":200,"w":300,"h":28})",
      sent[0]));
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"agent_effect","kind":"scroll","x":100,"y":200,"dy":-120})",
      sent[1]));
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"agent_effect","kind":"scroll","x":100,"y":200})",
             sent[2]));
}

// A kept completed task has no cursor to come back to (Mac :1428, :1459).
TEST_F(AgentCursorTest, AFinishedPersistentTaskLosesItsCursor) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300, R"(,"persistent":true)");
  ASSERT_TRUE(Cursor(5, 6));
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1")));
  EXPECT_FALSE(Cursor(7, 8) && !Sent(first_, "agent_cursor").empty());
}

// --- Editing and deleting it ------------------------------------------------

class AgentEditTest : public WatchedPillTest {
 protected:
  // The user holds control of the watched agent Space.
  void UserHolds() {
    Watch();
    Press("take_control");
  }
  // The result of a verb as the channel would answer it.
  AgentVerbResult Ask(const char* type, const std::string& payload) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = kCap;
    principal.capabilities = kAgentSpaceCapability;
    AgentVerbResult out;
    tasks()->RunAgentVerb(principal, type, payload,
                          [&out](const AgentVerbResult& r) { out = r; });
    host_.RunTasks();
    return out;
  }
  static uint32_t IdOfOpen(const std::string& open) { return OverlayId(open); }
  std::string LastOpenOf(ShellId shell, const char* kind) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        return json;
      }
    }
    return "";
  }
  void PressDialog(const char* button, const char* text = nullptr) {
    const std::string open = LastOpenOf(first_, "dialog");
    ASSERT_FALSE(open.empty());
    std::string json = "{\"v\":1,\"type\":\"button\",\"id\":" +
                       std::to_string(IdOfOpen(open)) + ",\"button\":\"" +
                       button + "\"";
    if (text) {
      json += std::string(",\"text\":\"") + text + "\"";
    }
    controller_.OnOverlayMessage(first_, (json + "}").c_str());
    host_.RunTasks();
  }
  void ChoosePicker(const char* kind, const char* item) {
    const std::string open = LastOpenOf(first_, kind);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        first_, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                 std::to_string(IdOfOpen(open)) + ",\"item\":\"" + item + "\"}")
                    .c_str());
    host_.RunTasks();
  }
  void AskPicker(const char* row, const char* page_kind) {
    OpenAreaMenu(first_);
    ChooseIn(first_, row);
    Page(first_, std::string("{\"v\":1,\"type\":\"") + page_kind +
                     "\",\"space_id\":\"agentspace-1\",\"x\":10,\"y\":40,"
                     "\"width\":24,\"height\":24,\"view_width\":1000,"
                     "\"view_height\":700}");
  }
  // Whether the Change Profile row itself (not its rows) is on: its members
  // end where its submenu starts.
  static bool ChangeProfileParentOn(const std::string& menu) {
    const std::string row = OverlayMenuRow(menu, "change_profile");
    EXPECT_FALSE(row.empty());
    return row.find("\"enabled\":false") == std::string::npos;
  }
  void ExpectNothingStored() {
    EXPECT_TRUE(source_.updates.empty());
    EXPECT_TRUE(source_.themes.empty());
    EXPECT_TRUE(source_.deletions.empty());
  }
};

// Mac AppController+Menu.swift:2340-2352: once the user holds control, only
// Change Profile stays off for an agent Space; the Space's other rows work.
TEST_F(AgentEditTest, WhileTheUserHoldsControlOnlyChangeProfileIsOff) {
  UserHolds();
  OpenAreaMenu(first_);
  const std::string area = LastMenu(first_);
  for (const char* row :
       {"rename_space", "change_icon", "edit_theme", "delete_space"}) {
    EXPECT_EQ(RowEnabled(area, row), std::optional<bool>(true)) << row;
  }
  EXPECT_EQ(RowEnabled(area, "change_profile:Default"),
            std::optional<bool>(false));
  EXPECT_FALSE(ChangeProfileParentOn(area));
  OpenAppMenu(first_);
  const std::string app = LastMenu(first_);
  for (const char* row :
       {"rename_space", "change_icon", "edit_theme", "delete_space"}) {
    EXPECT_EQ(RowEnabled(app, row), std::optional<bool>(true)) << row;
  }
  EXPECT_EQ(RowEnabled(app, "change_profile:Default"),
            std::optional<bool>(false));
  EXPECT_FALSE(ChangeProfileParentOn(app));
}

// Handed back, all five are off again.
TEST_F(AgentEditTest, HandedBackAllFiveAreOffAgain) {
  UserHolds();
  Press("hand_back");
  OpenAreaMenu(first_);
  const std::string area = LastMenu(first_);
  for (const char* row : {"rename_space", "change_icon", "edit_theme",
                          "delete_space", "change_profile:Default"}) {
    EXPECT_EQ(RowEnabled(area, row), std::optional<bool>(false)) << row;
  }
}

// Mac gives Delete to an agent Space whatever the count of user Spaces
// (SpaceManager.swift canDeleteSpace: "Agent Spaces are always deletable").
TEST_F(AgentEditTest, DeleteIsOnForTheOnlyStoredSpaceToo) {
  source_.spaces = {StyledSpace("default-space")};
  UserHolds();
  OpenAppMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "delete_space"),
            std::optional<bool>(true));
}

// A normal Space's rows are as they were.
TEST_F(AgentEditTest, ANormalSpacesRowsAreOn) {
  Start();
  OpenAreaMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "rename_space"),
            std::optional<bool>(true));
}

// Rename: the pip's name is the new one; the store never sees it; the
// task's own name and id in `list` are unchanged (Mac's list has no Space
// name: AgentSpaceRouter.swift:238-300).
TEST_F(AgentEditTest, RenameChangesThePipAndNothingStored) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "rename_space");
  PressDialog("rename", "Research");
  EXPECT_NE(ItemOf(first_, kAgentSpace).find("\"name\":\"Research\""),
            std::string::npos)
      << ItemOf(first_, kAgentSpace);
  ExpectNothingStored();
  const AgentVerbResult list = Ask("agentSpace.list", "{}");
  EXPECT_NE(list.fields_json.find("\"taskId\":\"t1\""), std::string::npos);
  EXPECT_NE(list.fields_json.find("\"spaceId\":\"agentspace-1\""),
            std::string::npos);
  EXPECT_EQ(list.fields_json.find("Research"), std::string::npos);
}

// The rename dialog starts from the Space's name.
TEST_F(AgentEditTest, TheRenameDialogHoldsTheCurrentName) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "rename_space");
  EXPECT_NE(LastOpenOf(first_, "dialog").find("\"R1\""), std::string::npos)
      << LastOpenOf(first_, "dialog");
}

// An edit survives the task's own changes (a new badge rebuilds the table).
TEST_F(AgentEditTest, TheNewNameSurvivesATaskChange) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "rename_space");
  PressDialog("rename", "Research");
  ASSERT_TRUE(Run("agentSpace.markError", R"({"taskId":"t1","message":"x"})"));
  EXPECT_NE(ItemOf(first_, kAgentSpace).find("\"name\":\"Research\""),
            std::string::npos);
}

// The rows say who may edit; the action says it too: a picker opened while
// the user held control changes nothing once the agent has it back.
TEST_F(AgentEditTest, AnEditAfterTheHandBackChangesNothing) {
  UserHolds();
  AskPicker("change_icon", "icon_picker");
  Press("hand_back");
  ChoosePicker("icon_picker", "phi:phi-icon-view-grid-add");
  EXPECT_EQ(ItemOf(first_, kAgentSpace).find("phi:phi-icon-view-grid-add"),
            std::string::npos);
}

TEST_F(AgentEditTest, ChangeIconReachesThePipAndNothingStored) {
  UserHolds();
  AskPicker("change_icon", "icon_picker");
  ChoosePicker("icon_picker", "phi:phi-icon-view-grid-add");
  EXPECT_NE(ItemOf(first_, kAgentSpace).find("phi:phi-icon-view-grid-add"),
            std::string::npos)
      << ItemOf(first_, kAgentSpace);
  ExpectNothingStored();
}

TEST_F(AgentEditTest, EditThemeReachesTheSpaceAndNothingStored) {
  UserHolds();
  AskPicker("edit_theme", "theme_picker");
  ChoosePicker("theme_picker", "coral");
  EXPECT_NE(ItemOf(first_, kAgentSpace).find("\"theme\":\"coral\""),
            std::string::npos)
      << ItemOf(first_, kAgentSpace);
  ExpectNothingStored();
}

// Delete asks first, as for a normal Space, with the agent Space's name.
TEST_F(AgentEditTest, DeleteAsksFirstAndCancelChangesNothing) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  const std::string dialog = LastOpenOf(first_, "dialog");
  EXPECT_NE(dialog.find("R1"), std::string::npos) << dialog;
  PressDialog("cancel");
  EXPECT_NE("", ItemOf(first_, kAgentSpace));
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_TRUE(Ask("agentSpace.ping", Task("t1")).ok);
}

// A confirmation answered after the agent got control back deletes nothing.
TEST_F(AgentEditTest, ADeleteConfirmedAfterTheHandBackChangesNothing) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  Press("hand_back");
  PressDialog("delete");
  EXPECT_TRUE(browsers_.closed.empty());
  EXPECT_NE("", ItemOf(first_, kAgentSpace));
  EXPECT_TRUE(Ask("agentSpace.ping", Task("t1")).ok);
}

// Mac spaceWasDeleted (AgentSpaceManager.swift:1443-1466): the task's
// record goes, the Browser closes, the window goes back to the Space it
// showed before, the pip goes; the agent learns it from `list` and from
// unknown_task.
TEST_F(AgentEditTest, DeleteEndsTheTask) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  PressDialog("delete");
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ("default-space", CurrentOf(first_));
  EXPECT_EQ(100, host_.presented_instance(first_));
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
  EXPECT_EQ("", PillOf(first_));
  EXPECT_FALSE(FogShown(first_));
  EXPECT_EQ(Ask("agentSpace.list", "{}").fields_json.find("t1"),
            std::string::npos);
  const AgentVerbResult ping = Ask("agentSpace.ping", Task("t1"));
  EXPECT_FALSE(ping.ok);
  EXPECT_EQ(AgentErrorCode::kUnknownTask, ping.code);
  ExpectNothingStored();
}

// A persistent task's record goes too (Mac drops it, :1443-1466).
TEST_F(AgentEditTest, DeletingAPersistentTaskDropsItToo) {
  Start();
  Laid(first_);
  TaskRuns("keep", 300, ",\"persistent\":true");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Press("take_control");
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  PressDialog("delete");
  EXPECT_EQ(std::vector<int64_t>{300}, browsers_.closed);
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
  EXPECT_EQ(AgentErrorCode::kUnknownTask,
            Ask("agentSpace.ping", Task("keep")).code);
}

// Another task is not touched.
TEST_F(AgentEditTest, DeletingOneLeavesTheOtherTask) {
  UserHolds();
  TaskRuns("t2", 301);
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  PressDialog("delete");
  EXPECT_EQ("", ItemOf(first_, kAgentSpace));
  EXPECT_NE("", ItemOf(first_, "agentspace-2"));
  EXPECT_TRUE(Ask("agentSpace.ping", Task("t2")).ok);
}

// --- An agent Space keeps profile data ---------------------------------------

// Mac asks isIncognito for the history rows, Move to Space and the writes,
// and isIsolated only for the pinned tabs and the bookmarks shown
// (BrowserState.swift:631-636, :899-907); an agent Space is isolated, not
// incognito. The user holds control here: while the agent
// does, the agent's lock greys the rows anyway.
class AgentDataTest : public AgentEditTest {
 protected:
  static std::string Visits() {
    return "[{\"url\":\"https://seen.example/\",\"title\":\"Seen page\","
           "\"visitTime\":1764000000000}]";
  }
  static std::string Closed() {
    return "{\"openTabs\":[],\"recentlyClosed\":[{\"sessionId\":77.0,"
           "\"title\":\"Closed page\",\"url\":\"https://closed.example/\"}]}";
  }
  std::string AppMenuOf(ShellId shell) {
    OpenAppMenu(shell);
    return LastMenu(shell);
  }
  // The menu of the agent's tab (id 300, TaskRuns).
  std::string AgentTabMenu() {
    Page(first_,
         "{\"v\":1,\"type\":\"tab_menu\",\"id\":300,\"x\":30,\"y\":40}");
    return LastMenu(first_);
  }
  // Whether a post to `shell`'s page from the `from`th on holds `part`.
  bool AnyPostHas(ShellId shell, size_t from, const char* part) {
    for (size_t i = from; i < host_.posts.size(); ++i) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(part) != std::string::npos) {
        return true;
      }
    }
    return false;
  }
  static bool Enabled(const std::string& menu, const char* id) {
    const std::string row = OverlayMenuRow(menu, id);
    return !row.empty() && row.find("\"enabled\":false") == std::string::npos;
  }
};

// Mac history_menu_bridge.mm:755-762: the closed and visited sections and
// Show Full History are there for a profile that is not off the record; the
// task's profile is a normal one (AgentSpaceManager.swift:713-720).
TEST_F(AgentDataTest, TheHistoryRowsAreThereAndOn) {
  host_.visited_json[300] = Visits();
  tabs_.search_json[300] = Closed();
  UserHolds();
  const std::string menu = AppMenuOf(first_);
  ASSERT_FALSE(menu.empty());
  for (const char* id : {"app_history_closed", "app_history_visited"}) {
    EXPECT_TRUE(HasItem(menu, id)) << id;  // Headings: never enabled.
  }
  for (const char* id :
       {"app_show_history", "app_closed:77", "app_visited:0"}) {
    EXPECT_TRUE(HasItem(menu, id)) << id;
    EXPECT_TRUE(Enabled(menu, id)) << id;
  }
}

// A press on a row acts on the agent's Browser, the one shown (Mac
// history_menu_cocoa_controller.mm:43-77: the profile's active Browser).
TEST_F(AgentDataTest, AVisitedRowOpensInTheAgentsBrowser) {
  host_.visited_json[300] = Visits();
  UserHolds();
  AppMenuOf(first_);
  tabs_.calls.clear();
  ChooseIn(first_, "app_visited:0");
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"navigate 300 https://seen.example/"},
            tabs_.calls);
}

TEST_F(AgentDataTest, AClosedRowIsRestoredIntoTheAgentsBrowser) {
  tabs_.search_json[300] = Closed();
  UserHolds();
  AppMenuOf(first_);
  tabs_.calls.clear();
  ChooseIn(first_, "app_closed:77");
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"openclosed 300 77"}, tabs_.calls);
}

// The visited pages are asked for as the agent's Browser is presented, as
// for a user's Space (rule 42).
TEST_F(AgentDataTest, ItsVisitedPagesAreAskedForWhenShown) {
  Watch();
  EXPECT_NE(
      std::find(host_.visited_reads.begin(), host_.visited_reads.end(), 300),
      host_.visited_reads.end());
}

// Mac Tab+Sidebar.swift:917-923: Move to Space asks isIncognito and offers
// the window's other Spaces.
TEST_F(AgentDataTest, TheTabMenuHasMoveToSpace) {
  UserHolds();
  const std::string menu = AgentTabMenu();
  ASSERT_FALSE(menu.empty());
  EXPECT_TRUE(HasItem(menu, "move_to_space"));
  EXPECT_TRUE(Enabled(menu, "move_to_space"));
  EXPECT_TRUE(HasItem(menu, "move:default-space"));
  EXPECT_TRUE(HasItem(menu, "move:s2"));
}

// Mac MainSplitViewController.swift:494-504 writes the width for every
// window.
TEST_F(AgentDataTest, ItsSidebarWidthIsWritten) {
  UserHolds();
  source_.saved_widths.clear();
  Page(first_, "{\"v\":1,\"type\":\"set_sidebar_width\",\"width\":300}");
  host_.RunTasks();
  EXPECT_EQ(std::vector<int32_t>{300}, source_.saved_widths);
}

// Mac BrowserState.swift:899-907: no pinned tabs are shown and none are
// written for it (the store's reads are not recorded by the fake).
TEST_F(AgentDataTest, NoPinnedTabsAreShownOrWritten) {
  source_.pins.records = {PinRecord{}};
  source_.pins.records[0].guid = "P";
  source_.pins.records[0].url = "https://p.example/";
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(AnyPostHas(first_, 0, "\"guid\":\"P\""));  // A user's Space.
  const size_t from = host_.posts.size();
  source_.pins.calls.clear();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  Press("take_control");
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_FALSE(AnyPostHas(first_, from, "\"guid\":\"P\""));
  // The whole state, as a reloaded page gets it: no pinned grid and no
  // bookmark section at all.
  const size_t reload = host_.posts.size();
  controller_.OnShellPageReady(first_);
  host_.RunTasks();
  ASSERT_TRUE(AnyPostHas(first_, reload, "\"tabs\":"));
  EXPECT_FALSE(AnyPostHas(first_, reload, "\"pinned\":{"));
  EXPECT_FALSE(AnyPostHas(first_, reload, "\"bookmarks\":{"));
}

// The pin and bookmark rows stay out of an agent Space (Mac
// shows them, Tab+Sidebar.swift:74-77, but its records go with the Space's
// store cascade, which a Linux agent Space has not).
TEST_F(AgentDataTest, ThePinAndBookmarkRowsStayOut) {
  UserHolds();
  const std::string tab = AgentTabMenu();
  ASSERT_FALSE(tab.empty());
  for (const char* id : {"pin", "add_bookmark", "add_to_folder"}) {
    EXPECT_FALSE(HasItem(tab, id)) << id;
  }
  EXPECT_FALSE(HasItem(AppMenuOf(first_), "app_bookmark_tab"));
  OpenAreaMenu(first_);
  EXPECT_FALSE(HasItem(LastMenu(first_), "new_folder"));
}

// Handed back, the agent's lock greys the history rows and the tab menu
// again.
TEST_F(AgentDataTest, HandedBackTheRowsAreGreyAgain) {
  host_.visited_json[300] = Visits();
  UserHolds();
  Press("hand_back");
  const std::string menu = AppMenuOf(first_);
  ASSERT_TRUE(HasItem(menu, "app_visited:0"));
  EXPECT_FALSE(Enabled(menu, "app_visited:0"));
  EXPECT_FALSE(Enabled(AgentTabMenu(), "move_to_space"));
}

// --- The agent's pages recoloured ------------------------------------------

class AgentPageColourTest : public AgentEditTest {
 protected:
  AgentPageColourTest() { controller_.SetAgentPageDevTools(&pages_); }
  ~AgentPageColourTest() override { controller_.SetAgentPageDevTools(nullptr); }
  // The Browsers whose pages a live session of the theme styles now (a
  // clearing one finishes within the tasks run here: the fake host runs a
  // delayed task at once).
  std::set<int64_t> Styled() {
    host_.RunTasks();
    std::set<int64_t> out;
    for (const uint64_t session : pages_.OpenSessions()) {
      for (const int64_t window : pages_.scopes[session]) {
        out.insert(window);
      }
    }
    return out;
  }
  // A page of the styled Browser `window` attaches; the sheet it is given,
  // "" for none.
  std::string SheetOfANewPage(int64_t window) {
    for (const uint64_t session : pages_.OpenSessions()) {
      if (pages_.scopes[session] != std::vector<int64_t>{window}) {
        continue;
      }
      const size_t before = pages_.sent.size();
      pages_.Attach(session, "S" + std::to_string(++pages_attached_));
      for (size_t i = before; i < pages_.sent.size(); ++i) {
        if (pages_.sent[i].second.find("addScriptToEvaluate") !=
            std::string::npos) {
          pages_.Answer(i, R"({"identifier":"1"})");
          return pages_.sent[i].second;
        }
      }
    }
    return "";
  }
  static std::string Carries(const std::string& theme_id) {
    return JsonQuoted(AgentPageInjectionScript(AgentPageThemeSheet(theme_id)));
  }

  FakePageDevTools pages_;
  int pages_attached_ = 0;
};

// Mac refreshOperatingPageTheme (AgentSpaceManager.swift:1494-1509): the
// pages of a task the agent holds are styled, whether or not a window shows
// it (Mac's mask, maskedTabId, needs no watcher), through a session that sees
// that Browser only.
TEST_F(AgentPageColourTest, TheAgentsPagesAreColouredWatchedOrNot) {
  Start();
  Laid(first_);
  EXPECT_TRUE(Styled().empty());
  TaskRuns("t1", 300);
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
  EXPECT_EQ(std::vector<std::string>{""}, pages_.opened);
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
  EXPECT_EQ(1u, pages_.opened.size());
}

// The agent Space's theme, the default one until the user picks another.
TEST_F(AgentPageColourTest, ThePagesGetTheSpacesThemeSheet) {
  Watch();
  const std::string add = SheetOfANewPage(300);
  EXPECT_NE(std::string::npos, add.find(Carries("pure"))) << add;
}

// Mac takeControl -> refreshOperatingMask -> clear (:963-984, :1494-1500);
// handBack styles again (:1100-1125).
TEST_F(AgentPageColourTest, TakeControlClearsAndHandBackColoursAgain) {
  Watch();
  SheetOfANewPage(300);
  const size_t before = pages_.sent.size();
  Press("take_control");
  bool removed = false;
  for (size_t i = before; i < pages_.sent.size(); ++i) {
    removed = removed || pages_.sent[i].second.find(
                             "getElementById('phi-agent-page-theme')?."
                             "remove()") != std::string::npos;
  }
  EXPECT_TRUE(removed);
  EXPECT_TRUE(Styled().empty());
  Press("hand_back");
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
}

// A theme the user chose while holding control colours the pages after the
// hand back (Mac resolves the theme at each refresh, :1502-1506).
TEST_F(AgentPageColourTest, AThemeChosenWhileTheUserHeldIsUsedAfter) {
  UserHolds();
  AskPicker("edit_theme", "theme_picker");
  ChoosePicker("theme_picker", "coral");
  EXPECT_TRUE(Styled().empty());
  Press("hand_back");
  const std::string add = SheetOfANewPage(300);
  EXPECT_NE(std::string::npos, add.find(Carries("coral"))) << add;
}

// agentSpace.handoff gives the page to the user; takeover takes it back.
TEST_F(AgentPageColourTest, AHandoffClearsAndATakeoverColoursAgain) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1")));
  EXPECT_TRUE(Styled().empty());
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1")));
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
}

// Mac taskDidComplete (:1421) and spaceWasDeleted (:1455) clear.
TEST_F(AgentPageColourTest, TheTasksEndClearsIt) {
  Watch();
  ASSERT_EQ(std::set<int64_t>{300}, Styled());
  Press("finish");
  EXPECT_TRUE(Styled().empty());
}

// Review: fog and style agree on a kept completed task, shown again too.
TEST_F(AgentPageColourTest, AKeptCompletedTaskIsNotColoured) {
  Start();
  Laid(first_);
  TaskRuns("keep", 300, ",\"persistent\":true");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  ASSERT_TRUE(FogShown(first_));
  ASSERT_EQ(std::set<int64_t>{300}, Styled());
  ASSERT_TRUE(Run("agentSpace.complete", Task("keep")));
  EXPECT_TRUE(Styled().empty());
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_FALSE(FogShown(first_));
  EXPECT_TRUE(Styled().empty());
}

TEST_F(AgentPageColourTest, DeletingTheSpaceLeavesNothingColoured) {
  UserHolds();
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  PressDialog("delete");
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  EXPECT_TRUE(Styled().empty());
  EXPECT_EQ(1u, pages_.opened.size());
}

TEST_F(AgentPageColourTest, ItsBrowserClosingClearsIt) {
  Watch();
  ASSERT_EQ(std::set<int64_t>{300}, Styled());
  host_.KillWindow(300);
  controller_.OnBrowserWindowClosing(300);
  EXPECT_TRUE(Styled().empty());
}

// The user's Spaces are never reached: every session is scoped to an agent
// task's Browser and nothing else.
TEST_F(AgentPageColourTest, NoSessionReachesAUsersBrowser) {
  Watch();
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
  for (const auto& [session, windows] : pages_.scopes) {
    EXPECT_EQ(std::vector<int64_t>{300}, windows);
  }
}

// Mac AgentSpaceManager.swift:1490-1493: the recolouring "follows the same
// signal as the native wash so the two can never disagree": in the window
// that shows the agent Space, fog and style
// come and go together.
TEST_F(AgentPageColourTest, TheFogAndTheStyleNeverDisagree) {
  Watch();
  auto agree = [this](const char* step) {
    EXPECT_EQ(FogShown(first_), Styled().count(300) == 1) << step;
  };
  agree("watched");
  EXPECT_TRUE(FogShown(first_));
  Press("take_control");
  agree("take control");
  Press("hand_back");
  agree("hand back");
  ASSERT_TRUE(Run("agentSpace.handoff", Task("t1")));
  agree("handoff");
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1")));
  agree("takeover");
  Press("finish");
  agree("finish");
  EXPECT_FALSE(FogShown(first_));
}

// --- "Show operated pages exactly as rendered" -----------------------------

// Mac refreshOperatingPageTheme (AgentSpaceManager.swift:1496-1500): with the
// switch on the pages of a task the agent holds are cleared; off again they
// are coloured again (the switch's notification re-runs it, :414-425).
TEST_F(AgentPageColourTest, TheUnstyledSwitchClearsAndOffColoursAgain) {
  Watch();
  ASSERT_EQ(std::set<int64_t>{300}, Styled());
  controller_.SetUnstyledOperatingPage(true);
  EXPECT_TRUE(Styled().empty());
  controller_.SetUnstyledOperatingPage(false);
  EXPECT_EQ(std::set<int64_t>{300}, Styled());
}

// The switch on before the task: its pages are never coloured, also after a
// takeover and a hand back.
TEST_F(AgentPageColourTest, WithTheSwitchOnATasksPagesAreNeverColoured) {
  controller_.SetUnstyledOperatingPage(true);
  Watch();
  EXPECT_TRUE(Styled().empty());
  EXPECT_TRUE(pages_.opened.empty());
  Press("take_control");
  Press("hand_back");
  EXPECT_TRUE(Styled().empty());
}

// A task the user holds is clear whichever way the switch goes.
TEST_F(AgentPageColourTest, ATakenOverTaskStaysClearEitherWay) {
  UserHolds();
  ASSERT_TRUE(Styled().empty());
  controller_.SetUnstyledOperatingPage(true);
  EXPECT_TRUE(Styled().empty());
  controller_.SetUnstyledOperatingPage(false);
  EXPECT_TRUE(Styled().empty());
}

class UnstyledPageTest : public WatchedPillTest {
 protected:
  // The last fog the overlay page of the first window was told of.
  std::string LastFog() {
    std::string fog;
    for (const auto& post : port_.posts) {
      if (post.shell == first_ &&
          post.json.find("\"kind\":\"fog\"") != std::string::npos) {
        fog = post.json;
      }
    }
    return fog;
  }
};

// Mac EdgeFogOverlayView.swift:133-141: the switch makes the fog draw
// nothing, and only that: the overlay keeps the same window, regions and
// keyboard, and the window's commands stay locked. Mac
// AgentSpaceOverlayView.swift:72-84: the shown pill is minimised and, off
// again, brought back out.
TEST_F(UnstyledPageTest, TheFogDrawsNothingAndStillHoldsTheInput) {
  Watch();
  ASSERT_TRUE(FogShown(first_));
  EXPECT_TRUE(Has(LastFog(), R"("transparent":false)")) << LastFog();
  EXPECT_TRUE(Has(PillOf(first_), R"("minimised":false)")) << PillOf(first_);
  const auto drawn = port_.shows.back();
  controller_.SetUnstyledOperatingPage(true);
  host_.RunTasks();
  ASSERT_TRUE(FogShown(first_));
  EXPECT_TRUE(Has(LastFog(), R"("transparent":true)")) << LastFog();
  EXPECT_TRUE(Has(PillOf(first_), R"("minimised":true)")) << PillOf(first_);
  const auto clear = port_.shows.back();
  EXPECT_EQ(drawn.rect, clear.rect);
  EXPECT_EQ(drawn.regions, clear.regions);
  EXPECT_EQ(drawn.margin, clear.margin);
  EXPECT_TRUE(clear.focus);
  commands_.calls.clear();
  tabs_.calls.clear();
  EXPECT_TRUE(Handled('T', kCtrl));
  EXPECT_TRUE(Handled('W', kCtrl));
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(tabs_.calls.empty());
  controller_.SetUnstyledOperatingPage(false);
  host_.RunTasks();
  EXPECT_TRUE(Has(LastFog(), R"("transparent":false)")) << LastFog();
  EXPECT_TRUE(Has(PillOf(first_), R"("minimised":false)")) << PillOf(first_);
}

// Mac AgentSpaceOverlayView.swift:49: a pill made while the switch is on
// starts minimised; Take control still gives the page to the user.
TEST_F(UnstyledPageTest, APillThatAppearsIsMinimisedAndTakeControlWorks) {
  controller_.SetUnstyledOperatingPage(true);
  Watch();
  EXPECT_TRUE(Has(LastFog(), R"("transparent":true)")) << LastFog();
  EXPECT_TRUE(Has(PillOf(first_), R"("minimised":true)")) << PillOf(first_);
  Press("take_control");
  EXPECT_FALSE(FogShown(first_));
  const std::string pill = PillOf(first_);
  EXPECT_TRUE(Has(pill, R"("user":true)")) << pill;
  EXPECT_TRUE(Has(pill, R"("minimised":true)")) << pill;
}

// --- The agent badge on the agent Space's operating tab ------------------

// Mac refreshOperatingMask (AgentSpaceManager.swift:1478-1492): while the
// agent holds control, the agent Space's active tab is active in
// AgentAnimationManager, which is what draws the row's agent badge
// (TabViewModel.swift:37-60); the tab active before is cleared first,
// so one tab at most; with the user in control none is.
class AgentRowBadgeTest : public WatchedPillTest {
 protected:
  // The ids of the rows of the last tabs slice posted to `shell` that carry
  // the agent mark.
  std::vector<int32_t> Badged(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::optional<base::Value> tabs =
          host_.posts[i].shell == shell
              ? StateSlice(host_.posts[i].json, "tabs")
              : std::nullopt;
      const base::ListValue* items =
          tabs && tabs->is_dict() ? tabs->GetDict().FindList("items") : nullptr;
      if (!items) {
        continue;
      }
      std::vector<int32_t> ids;
      for (const base::Value& row : *items) {
        if (row.is_dict() && row.GetDict().FindBool("agent") == true) {
          ids.push_back(row.GetDict().FindInt("id").value_or(-1));
        }
      }
      return ids;
    }
    return {};
  }
  bool TabsPosted(ShellId shell) {
    for (const auto& post : host_.posts) {
      const std::optional<base::Value> tabs =
          post.shell == shell ? StateSlice(post.json, "tabs") : std::nullopt;
      const base::ListValue* items =
          tabs && tabs->is_dict() ? tabs->GetDict().FindList("items") : nullptr;
      if (items && !items->empty()) {
        return true;
      }
    }
    return false;
  }
  // The agent's Browser 300 holds tabs 300 and 301, `active` focused, as
  // the framework reports it.
  void AgentTabs(int32_t active) {
    TabsSnapshot tabs;
    for (int32_t id : {300, 301}) {
      TabItem tab;
      tab.id = id;
      tab.url = "file:///agent.html";
      tab.title = "agent page";
      tab.active = id == active;
      tabs.items.push_back(tab);
    }
    tabs_.windows[300] = tabs;
    ViewOf view(300, tabs);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kBulk);
    host_.RunTasks();
  }
};

// Mac :1480 (ownership .agent): the operating tab's row has the badge.
TEST_F(AgentRowBadgeTest, TheActiveRowHasTheBadgeWhileTheAgentControls) {
  Watch();
  ASSERT_TRUE(FogShown(first_));
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{300});
  // No slice sent on the way into the Space badged another row (one tab at
  // most, Mac :1482-1487).
  for (const auto& post : host_.posts) {
    const std::optional<base::Value> tabs =
        post.shell == first_ ? StateSlice(post.json, "tabs") : std::nullopt;
    const base::ListValue* items =
        tabs && tabs->is_dict() ? tabs->GetDict().FindList("items") : nullptr;
    if (!items) {
      continue;
    }
    for (const base::Value& row : *items) {
      if (row.GetDict().FindBool("agent") == true) {
        EXPECT_EQ(row.GetDict().FindInt("id"), 300) << post.json;
      }
    }
  }
}

// Mac resumeAgentControl :1153-1171 (the agent's takeover) refreshes it
// too (:1163).
TEST_F(AgentRowBadgeTest, TheAgentsTakeoverBringsItBack) {
  Watch();
  Press("take_control");
  ASSERT_TRUE(Badged(first_).empty());
  ASSERT_TRUE(Run("agentSpace.takeover", Task("t1")));
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{300});
}

// Mac takeControl :976 and handBack :1115, :1143: the flip refreshes it.
TEST_F(AgentRowBadgeTest, TakeControlTakesItAwayAndHandBackBringsItBack) {
  Watch();
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{300});
  Press("take_control");
  EXPECT_TRUE(Badged(first_).empty());
  Press("hand_back");
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{300});
}

// Mac BrowserState.swift:1815-1818 and :1482-1487: another active tab
// takes it, the one before is cleared.
TEST_F(AgentRowBadgeTest, TheBadgeMovesWithTheActiveTab) {
  Watch();
  AgentTabs(300);
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{300});
  AgentTabs(301);
  EXPECT_EQ(Badged(first_), std::vector<int32_t>{301});
}

// A tab that becomes active while the user holds control has none (Mac
// :1480).
TEST_F(AgentRowBadgeTest, AnActiveTabChangeUnderTheUserBringsNoBadge) {
  Watch();
  Press("take_control");
  AgentTabs(301);
  EXPECT_TRUE(Badged(first_).empty());
}

// Mac taskDidComplete :1421-1423: the task's end clears it. The window
// leaves the agent Space, whose rows are then the user's.
TEST_F(AgentRowBadgeTest, TheBadgeGoesWhenTheTaskEnds) {
  Watch();
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{300});
  ASSERT_TRUE(Run("agentSpace.complete", Task("t1")));
  EXPECT_TRUE(Badged(first_).empty());
}

// A kept completed task shown again: no badge (agent_controls is false
// once the task finished; Mac removes the record, :1421-1430).
TEST_F(AgentRowBadgeTest, AKeptCompletedTaskShownAgainHasNoBadge) {
  Start();
  Laid(first_);
  TaskRuns("keep", 300, ",\"persistent\":true");
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  ASSERT_EQ(Badged(first_), std::vector<int32_t>{300});
  ASSERT_TRUE(Run("agentSpace.complete", Task("keep", ",\"keep\":true")));
  Page(first_,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  EXPECT_TRUE(Badged(first_).empty());
}

// The drive table marks a user's Space only: a drive of the agent's own
// tab adds nothing in the agent Space (Mac: a Space with a task never takes
// the user-tab path, WebContentViewController.swift:4157-4165).
TEST_F(AgentRowBadgeTest, TheDriveTableAddsNoBadgeInTheAgentSpace) {
  NoClockPort drive_port;
  AgentDriveTable drives(drive_port);
  controller_.SetAgentDrives(&drives);
  Watch();
  AgentTabs(300);
  Press("take_control");
  drives.OnDrove(301, 300, 9);
  host_.RunTasks();
  EXPECT_TRUE(Badged(first_).empty());
  controller_.SetAgentDrives(nullptr);
}

// A window that shows a user's Space while an agent task
// runs has no badge from it. Mac: refreshOperatingMask returns for a Space
// without a task (AgentSpaceManager.swift:1479), BrowserState.swift:
// 1815-1818 ("No-op for non-agent Spaces").
TEST_F(AgentRowBadgeTest, TheUsersSpaceHasNoBadgeFromTheAgentTask) {
  Start();
  Laid(first_);
  TaskRuns("t1", 300);
  ASSERT_TRUE(TabsPosted(first_));
  EXPECT_TRUE(Badged(first_).empty());
}

}  // namespace
}  // namespace phi_client
