// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings window inside the shell controller: Ctrl+, from the
// web page, the sidebar and the settings window itself; one window; the
// settings window's own keys; it never outlives the last Phi window
// (a Linux choice) and goes with
// the Phi windows at sign-out (Mac AccountSettingViewController.swift:
// 618-621 closeNonBrowserWindows).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/about_window.h"
#include "client/content_blocking.h"
#include "client/default_browser.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/peek.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/settings_window.h"
#include "client/shell_json.h"
#include "client/shortcut_table.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/sync_pane_source.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::ShellId;

constexpr uint32_t kC = kShellKeyCtrl;
constexpr int32_t kComma = 0xBC;

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class NoActions final : public SettingsActions {
 public:
  void SignOut() override {}
  bool SignedIn() const override { return true; }
  bool SyncOffered() const override { return false; }
  std::unique_ptr<SyncPaneSource> OpenSyncPane() override { return nullptr; }
  void RequestSignIn() override {}
  bool NewTabOpensOmnibox() const override { return false; }
  void SetNewTabOpensOmnibox(bool) override {}
  std::vector<SettingsSearchEngine> SearchEngines(
      const std::string&,
      std::string* selected) const override {
    selected->clear();
    return {};
  }
  bool SetDefaultSearchEngine(const std::string&, const std::string&) override {
    return true;
  }
  std::vector<ProfileEntry> Profiles() const override {
    return {{"Default", "Person 1", true, true, 1}};
  }
  std::vector<SpaceInfo> StoredSpaces() const override { return {}; }
  std::string DefaultSpaceId() const override { return ""; }
  std::vector<SettingsShortcutGroup> ShortcutGroups() const override {
    return shell ? shell->ShortcutGroupsForSettings()
                 : std::vector<SettingsShortcutGroup>();
  }
  void SetShortcut(int, const std::optional<ShortcutOverride>&) override {}
  // The controller whose table and Spaces the pane shows.
  const LinuxShellController* shell = nullptr;
  void CreateProfile(const std::string&) override {}
  void RenameProfile(const std::string&, const std::string&) override {}
  void SetSpaceIcon(const std::string&, const std::string&) override {}
  void SetSpaceTheme(const std::string&, const std::string&) override {}
  void DeleteProfile(const std::string&) override {}
  void RenameSpace(const std::string&, const std::string&) override {}
  void DeleteSpace(const std::string&) override {}
  void ChangeSpaceProfile(const std::string&, const std::string&) override {}
  bool CreateSpace(const std::string&,
                   const std::string&,
                   const std::string&,
                   const std::string&,
                   const std::string&) override {
    return false;
  }
  PinnedTabScope PinScope() const override { return PinnedTabScope::kProfile; }
  PinScopeChange ChangePinScope(PinnedTabScope, const std::string&) override {
    return PinScopeChange::kUnchanged;
  }
  void OpenDataPage(const std::string&, const std::string&) override {}
  void OpenAccountPage() override {}
  std::vector<UrlRule> UrlRules() const override { return {}; }
  bool ApplyUrlRuleEdits(const std::vector<UrlRuleEdit>&,
                         const std::vector<std::string>&) override {
    return false;
  }
  std::string SettingsProfile() const override { return "Default"; }
  std::optional<int> ArchiveAfterMinutes(const std::string&) const override {
    return std::nullopt;
  }
  bool SetArchiveAfterMinutes(const std::string&, int) override {
    return false;
  }
  std::optional<SettingsContentBlocking> ContentBlockingOf(
      const std::string&) const override {
    return std::nullopt;
  }
  void RefreshContentBlocking(const std::string&) override {}
  void SetContentBlockingCategory(const std::string&,
                                  ContentBlockingCategory,
                                  bool) override {}
  void SetContentBlockingList(const std::string&,
                              const std::string&,
                              bool) override {}
  void DownloadContentBlockingList(const std::string&,
                                   const std::string&) override {}
  void AddContentBlockingCustomList(const std::string&,
                                    const std::string&,
                                    const std::string&,
                                    const std::string&,
                                    const std::string&) override {}
  void RemoveContentBlockingCustomList(const std::string&,
                                       const std::string&) override {}
  std::string DownloadDirectory(const std::string&) const override {
    return "";
  }
  bool SetDownloadDirectory(const std::string&,
                            const std::string& dir) override {
    written = dir;
    return true;
  }
  bool DeveloperMode() const override { return false; }
  void SetDeveloperMode(bool) override {}
  bool DoubleClickToCloseTabs() const override { return false; }
  void SetDoubleClickToCloseTabs(bool) override {}
  bool RestoreLastSession() const override { return true; }
  void SetRestoreLastSession(bool) override {}
  bool GroupTabsOpenedFromLinks() const override { return false; }
  void SetGroupTabsOpenedFromLinks(bool) override {}
  int Appearance() const override { return 0; }
  void SetAppearance(int) override {}
  bool NewTabsAtTop() const override { return false; }
  void SetNewTabsAtTop(bool) override {}
  bool AlwaysShowUrlPath() const override { return false; }
  void SetAlwaysShowUrlPath(bool) override {}
  bool ShowOpenTabIndicators() const override { return false; }
  void SetShowOpenTabIndicators(bool) override {}
  bool ShowUnloadedTabIndicators() const override { return true; }
  void SetShowUnloadedTabIndicators(bool) override {}
  bool PeekViewEnabled() const override { return true; }
  void SetPeekViewEnabled(bool /*on*/) override {}
  bool AutoPeekViewEnabled() const override { return true; }
  void SetAutoPeekViewEnabled(bool /*on*/) override {}
  bool AutoPeekSameSiteLinks() const override { return false; }
  void SetAutoPeekSameSiteLinks(bool /*on*/) override {}
  PeekSize PeekPanelSize() const override { return PeekSize::kLarge; }
  void SetPeekPanelSize(PeekSize /*size*/) override {}
  LayoutMode LayoutModeSetting() const override {
    return LayoutMode::kPerformance;
  }
  void SetLayoutMode(LayoutMode /*mode*/) override {}
  bool KeepPinnedTabsLoaded() const override { return true; }
  DefaultBrowserState DefaultBrowserStatus() const override {
    return DefaultBrowserState::kUnknown;
  }
  void CheckDefaultBrowser() override {}
  void SetAsDefaultBrowser() override {}
  void SetKeepPinnedTabsLoaded(bool) override {}
  bool AutoPictureInPicture() const override { return true; }
  void SetAutoPictureInPicture(bool) override {}
  bool UnstyledOperatingPage() const override { return false; }
  void SetUnstyledOperatingPage(bool) override {}
  bool UserSpaceOperations() const override { return false; }
  void SetUserSpaceOperations(bool) override {}
  bool AgentAccess() const override { return false; }
  void SetAgentAccess(bool) override {}
  std::vector<std::string> AgentDisallowedProfiles() const override {
    return {};
  }
  void SetAgentProfileAllowed(const std::string&, bool) override {}
  std::string written;
};

class SettingsControllerTest : public testing::Test {
 protected:
  SettingsControllerTest()
      : controller_(&host_, &NoResource, 10, 4), settings_(&host_) {
    SpaceInfo space;
    space.id = "default-space";
    space.name = "Default";
    space.color = "#112233";
    space.profile_id = "Default";
    source_.spaces = {space};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetAccessGate(&gate_);
    controller_.SetSettings(&settings_);
    settings_.SetActions(&actions_);
    actions_.shell = &controller_;
  }
  void TearDown() override { host_.RunTasks(); }

  // Shell 1 with instance 100 presented.
  ShellId OpenWithInstance() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    return shell;
  }
  bool ShellKey(ShellId shell, int64_t window, int32_t vk, uint32_t mods) {
    bool handled = false;
    controller_.OnShellKey(shell, window, vk, mods, &handled);
    return handled;
  }
  bool PageKey(int64_t window, int32_t vk, uint32_t mods) {
    bool handled = false;
    controller_.OnPageKey(window, vk, (mods & kC) != 0,
                          (mods & kShellKeyShift) != 0, false, &handled);
    return handled;
  }
  // The settings window, opened with Ctrl+, from the sidebar.
  ShellId SettingsUp(ShellId phi) {
    ShellKey(phi, 100, kComma, kC);
    host_.RunTasks();
    return settings_.shell();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeGate gate_;
  NoActions actions_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  SettingsWindow settings_;
};

// The settings window has the system's frame and no island;
// island colours from its page are not handed on.
TEST_F(SettingsControllerTest, IslandColoursFromTheSettingsPageGoNowhere) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  ASSERT_NE(settings, 0);
  controller_.OnShellPageMessage(
      settings, R"({"v":1,"type":"island_colors","ground":"#B5D896FF",)"
                R"("glyph":"#000000D9","hover":"#00000014"})");
  EXPECT_TRUE(host_.island_colors.empty());
}

TEST_F(SettingsControllerTest, CtrlCommaInTheSidebarOpensTheSettingsWindow) {
  const ShellId phi = OpenWithInstance();
  EXPECT_TRUE(ShellKey(phi, 100, kComma, kC));
  EXPECT_EQ(settings_.shell(), 0) << "opened inside the callback";
  host_.RunTasks();
  ASSERT_NE(settings_.shell(), 0);
  EXPECT_EQ(host_.kinds[settings_.shell()], phi_framework::kShellKindSettings);
}

TEST_F(SettingsControllerTest, CtrlCommaInTheWebPageOpensTheSettingsWindow) {
  OpenWithInstance();
  EXPECT_TRUE(PageKey(100, kComma, kC));
  host_.RunTasks();
  EXPECT_NE(settings_.shell(), 0);
}

TEST_F(SettingsControllerTest, NothingOpensBehindTheAccessGate) {
  const ShellId phi = OpenWithInstance();
  gate_.open = false;  // Mac AppController+Menu.swift:3635-3637.
  ShellKey(phi, 100, kComma, kC);
  host_.RunTasks();
  EXPECT_EQ(settings_.shell(), 0);
}

TEST_F(SettingsControllerTest, OpeningAgainRaisesTheOneWindow) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  const int creates = host_.create_calls;
  PageKey(100, kComma, kC);
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates);
  EXPECT_EQ(settings_.shell(), settings);
  EXPECT_EQ(host_.shows.back(), settings);
}

TEST_F(SettingsControllerTest, CtrlCommaInTheSettingsWindowRaisesIt) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  const size_t shows = host_.shows.size();
  EXPECT_TRUE(ShellKey(settings, 0, kComma, kC));
  host_.RunTasks();
  EXPECT_EQ(host_.shows.size(), shows + 1);
  EXPECT_EQ(host_.shows.back(), settings);
}

TEST_F(SettingsControllerTest, CtrlWAndCtrlShiftWCloseOnlyTheSettingsWindow) {
  for (const uint32_t mods : {kC, kC | kShellKeyShift}) {
    const ShellId phi = settings_.shell() == 0 && host_.shows.empty()
                            ? OpenWithInstance()
                            : host_.shows[0];
    const ShellId settings = SettingsUp(phi);
    host_.closes.clear();
    host_.close_requests.clear();
    EXPECT_TRUE(ShellKey(settings, 0, 'W', mods));
    host_.RunTasks();
    EXPECT_EQ(host_.closes, std::vector<ShellId>{settings});
    EXPECT_TRUE(host_.close_requests.empty());
    EXPECT_TRUE(commands_.calls.empty());
    EXPECT_EQ(settings_.shell(), 0);
  }
}

TEST_F(SettingsControllerTest, BrowserShortcutsDoNothingInTheSettingsWindow) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  for (const int32_t vk :
       {int32_t{'T'}, int32_t{'N'}, int32_t{'1'}, int32_t{'L'}, int32_t{'R'}}) {
    EXPECT_TRUE(ShellKey(settings, 0, vk, kC)) << vk;
  }
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(settings_.shell(), settings);
}

// A Chromium command on a key of the user's is taken and runs nothing in
// the settings window, as the browser's other shortcuts.
TEST_F(SettingsControllerTest, AChromiumCommandsNewKeyRunsNothingHere) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  controller_.SetShortcutOverrides(
      {{37000, {ShortcutOverride::Kind::kCustom, {'F', kC | kShellKeyShift}}}});
  EXPECT_TRUE(ShellKey(settings, 0, 'F', kC | kShellKeyShift));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(settings_.shell(), settings);
}

TEST_F(SettingsControllerTest, AnUnmappedKeyIsLeftToTheSettingsPage) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  EXPECT_FALSE(ShellKey(settings, 0, 'A', kC));
  EXPECT_FALSE(ShellKey(settings, 0, 0x1B, 0));  // Escape: the page's.
}

// The chord asks first, on the Phi window (raised); the
// chord again quits.
TEST_F(SettingsControllerTest, CtrlQInTheSettingsWindowQuits) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  ShellKey(settings, 0, 'Q', kC);
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(host_.shows.back(), phi);
  ShellKey(settings, 0, 'Q', kC);
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 1);
}

// The posts to the settings shell that are states, from `from` on.
std::vector<std::string> StatesTo(const FakeShellHost& host,
                                  ShellId shell,
                                  size_t from) {
  std::vector<std::string> states;
  for (size_t i = from; i < host.posts.size(); ++i) {
    if (host.posts[i].shell == shell &&
        host.posts[i].json.find("\"set_state\"") != std::string::npos) {
      states.push_back(host.posts[i].json);
    }
  }
  return states;
}

constexpr char kRecordingOn[] =
    R"({"v":1,"type":"set_shortcut_recording","text":"on"})";
constexpr char kRecordingOff[] =
    R"({"v":1,"type":"set_shortcut_recording","text":"off"})";

// While the page records a shortcut every key the window's shell takes is
// the page's (Mac ShortcutsSettingsView.swift:167-178 swallows them all).
TEST_F(SettingsControllerTest, WhileRecordingAKeyGoesToThePageAndRunsNothing) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  controller_.OnShellPageReady(settings);
  controller_.OnShellPageMessage(settings, kRecordingOn);
  for (const int32_t vk : {int32_t{'T'}, int32_t{'W'}, int32_t{'Q'}, kComma}) {
    host_.closes.clear();
    const size_t shows = host_.shows.size();
    const size_t posts = host_.posts.size();
    EXPECT_TRUE(ShellKey(settings, 0, vk, kC)) << vk;
    host_.RunTasks();
    const std::vector<std::string> states = StatesTo(host_, settings, posts);
    ASSERT_EQ(states.size(), 1u) << vk;
    EXPECT_NE(states[0].find("\"shortcut_key\""), std::string::npos) << vk;
    EXPECT_NE(states[0].find("\"vk\":" + std::to_string(vk)), std::string::npos)
        << vk;
    EXPECT_TRUE(host_.closes.empty()) << vk;
    EXPECT_EQ(host_.shows.size(), shows) << vk;  // Nothing raised or asked.
  }
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(settings_.shell(), settings);
}

TEST_F(SettingsControllerTest, AfterRecordingTheWindowsKeysWorkAgain) {
  const ShellId phi = OpenWithInstance();
  ShellId settings = SettingsUp(phi);
  controller_.OnShellPageReady(settings);
  controller_.OnShellPageMessage(settings, kRecordingOn);
  controller_.OnShellPageMessage(settings, kRecordingOff);
  ShellKey(settings, 0, 'W', kC);
  host_.RunTasks();
  EXPECT_EQ(settings_.shell(), 0);
  settings = SettingsUp(phi);
  controller_.OnShellPageReady(settings);
  controller_.OnShellPageMessage(settings, kRecordingOn);
  controller_.OnShellPageMessage(settings, kRecordingOff);
  ShellKey(settings, 0, 'Q', kC);
  host_.RunTasks();
  ShellKey(settings, 0, 'Q', kC);
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 1);
}

TEST_F(SettingsControllerTest, APhiWindowsKeysRunWhileTheSettingsPageRecords) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  controller_.OnShellPageReady(settings);
  controller_.OnShellPageMessage(settings, kRecordingOn);
  commands_.calls.clear();
  EXPECT_TRUE(ShellKey(phi, 100, 'T', kC));
  host_.RunTasks();
  EXPECT_FALSE(commands_.calls.empty());
}

TEST_F(SettingsControllerTest,
       TheAboutWindowsKeysWorkWhileTheSettingsPageRecords) {
  AboutWindow about(&host_);
  controller_.SetAbout(&about);
  const ShellId settings = SettingsUp(OpenWithInstance());
  controller_.OnShellPageReady(settings);
  controller_.OnShellPageMessage(settings, kRecordingOn);
  controller_.OpenAbout();
  const ShellId shell = about.shell();
  ASSERT_NE(shell, 0);
  const size_t posts = host_.posts.size();
  EXPECT_TRUE(ShellKey(shell, 0, 'W', kC));
  host_.RunTasks();
  EXPECT_EQ(about.shell(), 0);
  EXPECT_EQ(settings_.shell(), settings);
  EXPECT_TRUE(StatesTo(host_, settings, posts).empty());
  controller_.SetAbout(nullptr);
}

TEST_F(SettingsControllerTest, NewShortcutOverridesSendOneStateWithTheKey) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  controller_.OnShellPageReady(settings);
  const size_t posts = host_.posts.size();
  ShortcutOverride custom;
  custom.kind = ShortcutOverride::Kind::kCustom;
  custom.key = {'E', kC | phi_framework::kShellKeyAlt};
  controller_.SetShortcutOverrides({{kCommandIdReload, custom}});
  const std::vector<std::string> states = StatesTo(host_, settings, posts);
  ASSERT_EQ(states.size(), 1u);
  EXPECT_NE(states[0].find("\"key\":\"E\""), std::string::npos);
}

TEST_F(SettingsControllerTest,
       AStoreChangeOfTheSpacesSendsOneStateWithTheName) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  controller_.OnShellPageReady(settings);
  const size_t posts = host_.posts.size();
  source_.spaces[0].name = "Renamed";
  StoreChange change;
  change.spaces = true;
  ASSERT_NE(source_.observer, nullptr);
  source_.observer->OnStoreChanged(change);
  const std::vector<std::string> states = StatesTo(host_, settings, posts);
  ASSERT_EQ(states.size(), 1u);
  EXPECT_NE(states[0].find("\"space_name\":\"Renamed\""), std::string::npos);
}

TEST_F(SettingsControllerTest, AnIncognitoSpaceMadeSendsAStateWithItsName) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  controller_.OnShellPageReady(settings);
  const size_t posts = host_.posts.size();
  ShellKey(phi, 100, 'N', kC | phi_framework::kShellKeyAlt);
  host_.RunTasks();
  std::vector<std::string> states = StatesTo(host_, settings, posts);
  ASSERT_EQ(states.size(), 1u);
  EXPECT_NE(states.back().find("\"space_name\":\"Incognito\""),
            std::string::npos);
}

TEST_F(SettingsControllerTest, TheSettingsShellsEventsReachTheWindow) {
  const ShellId settings = SettingsUp(OpenWithInstance());
  const size_t posts = host_.posts.size();
  controller_.OnShellPageReady(settings);
  ASSERT_EQ(host_.posts.size(), posts + 1);
  EXPECT_NE(host_.posts.back().json.find("set_state"), std::string::npos);
  controller_.OnShellPageMessage(settings, R"({"v":1,"type":"set_close"})");
  host_.RunTasks();
  EXPECT_EQ(settings_.shell(), 0);
}

TEST_F(SettingsControllerTest, TheTitleBarsCloseClosesOnlyTheSettingsWindow) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  controller_.OnShellCloseRequested(settings);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{settings});
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ(settings_.shell(), 0);
}

TEST_F(SettingsControllerTest, TheLastPhiWindowTakesTheSettingsWindowAlong) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  controller_.OnShellClosed(phi);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{settings});
  EXPECT_EQ(settings_.shell(), 0);
}

// The framework closed the window itself, outside the client's own close;
// the next Open makes a new one.
TEST_F(SettingsControllerTest,
       AWindowTheFrameworkClosedIsForgottenAndOpensNew) {
  const ShellId window = SettingsUp(OpenWithInstance());
  ASSERT_NE(window, 0);
  const int creates = host_.create_calls;
  controller_.OnShellClosed(window);
  EXPECT_EQ(settings_.shell(), 0);
  settings_.Open();
  EXPECT_EQ(host_.create_calls, creates + 1);
  EXPECT_NE(settings_.shell(), 0);
  EXPECT_NE(settings_.shell(), window);
}

TEST_F(SettingsControllerTest, ASecondPhiWindowClosingLeavesItOpen) {
  const ShellId phi = OpenWithInstance();
  commands_.calls.clear();
  const ShellId second = framework_.ChromiumBrowser(200);
  ASSERT_NE(second, 0);
  ASSERT_NE(second, phi);
  const ShellId settings = SettingsUp(phi);
  controller_.OnShellClosed(second);
  EXPECT_EQ(settings_.shell(), settings);
  EXPECT_TRUE(host_.closes.empty());
}

// The About window's links: a new tab of the current Space of the Phi window
// used last, which is raised.
TEST_F(SettingsControllerTest, APageOpensInANewTabOfTheWindowUsedLast) {
  const ShellId phi = OpenWithInstance();
  SettingsUp(phi);
  commands_.calls.clear();
  host_.shows.clear();
  controller_.OpenTabInLastWindow("chrome://settings/privacy");
  EXPECT_EQ(commands_.calls, std::vector<std::string>{
                                 "new_tab 100 'chrome://settings/privacy'"});
  EXPECT_EQ(host_.shows, std::vector<ShellId>{phi});
  EXPECT_TRUE(host_.last_activate);
}

TEST_F(SettingsControllerTest, WithNoPhiWindowNoPageOpens) {
  controller_.OpenTabInLastWindow("chrome://settings/privacy");
  EXPECT_TRUE(commands_.calls.empty());
}

// A profile's data link opens in a Browser of THAT
// profile (Mac ProfileManager.swift:591-604, chrome_pages.cc:476-496).
constexpr char kClearData[] = "chrome://settings/clearBrowserData";

TEST_F(SettingsControllerTest, AProfilePageOpensInTheShownSpaceOfThatProfile) {
  const ShellId phi = OpenWithInstance();
  SettingsUp(phi);
  commands_.calls.clear();
  host_.shows.clear();
  controller_.OpenProfilePage("Default", kClearData);
  host_.RunTasks();
  EXPECT_EQ(commands_.calls,
            std::vector<std::string>{
                "new_tab 100 'chrome://settings/clearBrowserData'"});
  EXPECT_EQ(host_.shows, std::vector<ShellId>{phi});
  EXPECT_TRUE(host_.last_activate);
}

// A second Space, of the second profile, in the strip.
SpaceInfo WorkSpace(const std::string& id) {
  SpaceInfo space;
  space.id = id;
  space.name = id;
  space.color = "#112233";
  space.profile_id = "Profile 1";
  return space;
}

TEST_F(SettingsControllerTest,
       AProfilePageSwitchesToASpaceOfThatProfileAndWaitsForItsBrowser) {
  source_.spaces.push_back(WorkSpace("work"));
  const ShellId phi = OpenWithInstance();
  SettingsUp(phi);
  commands_.calls.clear();
  host_.shows.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  host_.RunTasks();
  EXPECT_EQ(source_.saved, std::vector<std::string>{"work"});
  EXPECT_EQ(instances_.requested_profiles,
            std::vector<std::string>{"Profile 1"});
  EXPECT_TRUE(commands_.calls.empty()) << "no Browser of the profile yet";
  EXPECT_EQ(host_.shows, std::vector<ShellId>{phi});
  EXPECT_TRUE(host_.last_activate);
  host_.shows.clear();
  framework_.RequestedBrowser(200, 1, "Profile 1");
  EXPECT_TRUE(commands_.calls.empty()) << "opened inside the creation";
  host_.RunTasks();
  EXPECT_TRUE(host_.shows.empty()) << "raised once, at the press";
  EXPECT_EQ(commands_.calls,
            std::vector<std::string>{
                "new_tab 200 'chrome://settings/clearBrowserData'"});
}

TEST_F(SettingsControllerTest,
       AProfilePageGoesToTheSpaceOfThatProfileShownLastInTheWindow) {
  source_.spaces.push_back(WorkSpace("work-a"));
  source_.spaces.push_back(WorkSpace("work-b"));
  const ShellId phi = OpenWithInstance();
  ShellKey(phi, 100, '3', kC);  // work-b.
  host_.RunTasks();
  framework_.RequestedBrowser(200, 1, "Profile 1");
  ShellKey(phi, 200, '1', kC);  // Back to the default Space.
  host_.RunTasks();
  commands_.calls.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  EXPECT_EQ(source_.saved.back(), "work-b");
  EXPECT_EQ(commands_.calls,
            std::vector<std::string>{
                "new_tab 200 'chrome://settings/clearBrowserData'"})
      << "its Browser is there: at once";
}

// Guards: never a tab in a Browser of another profile.
TEST_F(SettingsControllerTest, AProfileThatNoSpaceUsesOpensNothing) {
  OpenWithInstance();
  commands_.calls.clear();
  host_.shows.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(host_.shows.empty());
  EXPECT_TRUE(source_.saved.empty());
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

TEST_F(SettingsControllerTest, ARefusedBrowserOpensNothing) {
  source_.spaces.push_back(WorkSpace("work"));
  OpenWithInstance();
  commands_.calls.clear();
  host_.shows.clear();
  instances_.next_token_fails = true;
  controller_.OpenProfilePage("Profile 1", kClearData);
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(host_.shows.empty());
  EXPECT_TRUE(source_.saved.empty()) << "the window stays where it was";
}

TEST_F(SettingsControllerTest, EachPressWhileTheBrowserIsOnItsWayOpensATab) {
  source_.spaces.push_back(WorkSpace("work"));
  OpenWithInstance();
  commands_.calls.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  controller_.OpenProfilePage("Profile 1", "chrome://settings/privacy");
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  framework_.RequestedBrowser(200, 1, "Profile 1");
  host_.RunTasks();
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{
                "new_tab 200 'chrome://settings/clearBrowserData'",
                "new_tab 200 'chrome://settings/privacy'"}));
}

TEST_F(SettingsControllerTest, APageIsNotKeptForASpaceWithNoBrowserOnTheWay) {
  // No Space uses the startup Browser's profile ("Default"): it is closed,
  // and the Browser asked for the window's Space in its place is refused.
  source_.spaces[0].profile_id = "Profile 1";
  SpaceInfo home = WorkSpace("home");
  home.profile_id = "Profile 2";
  source_.spaces.push_back(home);
  instances_.next_token_fails = true;
  const ShellId phi = OpenWithInstance();
  instances_.next_token_fails = false;
  ASSERT_EQ(instances_.requested_profiles,
            std::vector<std::string>{"Profile 1"});
  commands_.calls.clear();
  host_.shows.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  EXPECT_TRUE(host_.shows.empty());
  // Away and back: the Space asks for its Browser again.
  ShellKey(phi, 0, '2', kC);
  host_.RunTasks();
  ShellKey(phi, 0, '1', kC);
  host_.RunTasks();
  framework_.RequestedBrowser(200, instances_.next_token - 1, "Profile 1");
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty()) << "a press of long ago opened";
}

TEST_F(SettingsControllerTest, TheShownSpaceWinsOverOneListedBeforeIt) {
  SpaceInfo first = WorkSpace("first");
  first.profile_id = "Default";
  source_.spaces.insert(source_.spaces.begin(), first);
  source_.last_active = "default-space";
  OpenWithInstance();
  commands_.calls.clear();
  source_.saved.clear();
  controller_.OpenProfilePage("Default", kClearData);
  EXPECT_TRUE(source_.saved.empty()) << "no switch";
  EXPECT_EQ(commands_.calls,
            std::vector<std::string>{
                "new_tab 100 'chrome://settings/clearBrowserData'"});
}

TEST_F(SettingsControllerTest, ABrowserGoneBeforeItsPageTaskOpensNothing) {
  source_.spaces.push_back(WorkSpace("work"));
  OpenWithInstance();
  commands_.calls.clear();
  controller_.OpenProfilePage("Profile 1", kClearData);
  framework_.RequestedBrowser(200, 1, "Profile 1");
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(SettingsControllerTest, TheSettingsProfileIsTheWindowUsedLasts) {
  // Without a window: Chromium's first profile directory.
  EXPECT_EQ(controller_.ProfileForSettings(), "Default");
  source_.spaces[0].profile_id = "Profile 2";
  controller_.SetSpaces(&source_, &instances_);
  OpenWithInstance();
  EXPECT_EQ(controller_.ProfileForSettings(), "Profile 2");
}

// The framework's answer to ChooseFolder (rule 46)
// reaches the settings window by its shell.
TEST_F(SettingsControllerTest, TheFolderAnswerReachesTheSettingsWindow) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  settings_.OnPageReady(settings);
  settings_.OnPageMessage(
      settings, R"({"v":1,"type":"set_folder","profile_id":"Default"})");
  host_.RunTasks();
  ASSERT_EQ(host_.folder_asks.size(), 1u);
  controller_.OnFolderChosen(phi, "/tmp/not-mine");
  EXPECT_EQ(actions_.written, "");
  controller_.OnFolderChosen(settings, "/tmp/mine");
  EXPECT_EQ(actions_.written, "/tmp/mine");
}

TEST_F(SettingsControllerTest, SignOutsCloseAllTakesTheSettingsWindowAlong) {
  const ShellId phi = OpenWithInstance();
  const ShellId settings = SettingsUp(phi);
  controller_.CloseAllWindows();
  EXPECT_EQ(settings_.shell(), 0);
  EXPECT_EQ(host_.closes, (std::vector<ShellId>{phi, settings}));
}

}  // namespace
}  // namespace phi_client
