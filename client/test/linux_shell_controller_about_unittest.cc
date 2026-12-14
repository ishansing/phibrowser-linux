// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The About window inside the shell controller: the
// menu row and its dispatch (also behind the access gate: Mac
// AppController+Menu.swift:3979-3982 lets About through when the browser cannot
// be used), one window, its own keys, it goes with the last Phi window and at
// sign-out (Mac closeNonBrowserWindows).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/about_window.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/settings_window.h"
#include "client/space_model.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::ShellId;

constexpr uint32_t kC = kShellKeyCtrl;

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class FakeAbout final : public AboutActions {
 public:
  void OpenLink(const std::string& url) override { links.push_back(url); }
  std::vector<std::string> links;
};

class AboutControllerTest : public testing::Test {
 protected:
  AboutControllerTest()
      : controller_(&host_, &NoResource, 10, 4), about_(&host_) {
    SpaceInfo space;
    space.id = "default-space";
    space.name = "Default";
    space.color = "#112233";
    space.profile_id = "Default";
    source_.spaces = {space};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetAccessGate(&gate_);
    controller_.SetAbout(&about_);
    about_.SetActions(&actions_);
  }
  void TearDown() override { host_.RunTasks(); }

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
  // The About window, opened as the menu row does.
  ShellId AboutUp() {
    controller_.OpenAbout();
    return about_.shell();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeGate gate_;
  FakeAbout actions_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  AboutWindow about_;
};

TEST_F(AboutControllerTest, OpeningTwiceRaisesTheOneWindow) {
  OpenWithInstance();
  const ShellId about = AboutUp();
  ASSERT_NE(about, 0);
  EXPECT_EQ(host_.kinds[about], phi_framework::kShellKindAbout);
  const size_t shows = host_.shows.size();
  controller_.OpenAbout();
  EXPECT_EQ(about_.shell(), about);
  EXPECT_EQ(host_.shows.size(), shows + 1);
  EXPECT_EQ(host_.shows.back(), about);
}

// Mac validates About as allowed when the browser cannot be used
// (AppController+Menu.swift:3979-3982, also :3541-3555 during a guest
// transition), so the access gate does not matter.
TEST_F(AboutControllerTest, TheAccessGateDoesNotKeepItShut) {
  gate_.open = false;
  controller_.OpenAbout();
  EXPECT_NE(about_.shell(), 0);
}

TEST_F(AboutControllerTest, CtrlWAndCtrlShiftWCloseOnlyTheAboutWindow) {
  for (const uint32_t mods : {kC, kC | kShellKeyShift}) {
    const ShellId phi =
        host_.shows.empty() ? OpenWithInstance() : host_.shows[0];
    const ShellId about = AboutUp();
    host_.closes.clear();
    host_.close_requests.clear();
    EXPECT_TRUE(ShellKey(about, 0, 'W', mods));
    host_.RunTasks();
    EXPECT_EQ(host_.closes, std::vector<ShellId>{about});
    EXPECT_TRUE(host_.close_requests.empty());
    EXPECT_TRUE(commands_.calls.empty());
    EXPECT_EQ(about_.shell(), 0);
    (void)phi;
  }
}

// Ctrl+Shift+L does nothing in the About window, as every browser
// command there; no mode is stored.
TEST_F(AboutControllerTest, TheLayoutChordDoesNothingInTheAboutWindow) {
  std::vector<LayoutMode> stored;
  controller_.SetLayoutModeStore(
      [&stored](LayoutMode mode) { stored.push_back(mode); });
  OpenWithInstance();
  const ShellId about = AboutUp();
  EXPECT_TRUE(ShellKey(about, 0, 'L', kC | kShellKeyShift));
  host_.RunTasks();
  EXPECT_TRUE(stored.empty());
}

// Mac disables the View rows while the browser cannot be used
// (AppController+Menu.swift:3711, canUseBrowser): nothing is stored behind a
// shut access gate either.
TEST_F(AboutControllerTest, TheLayoutChordDoesNothingBehindAShutGate) {
  std::vector<LayoutMode> stored;
  controller_.SetLayoutModeStore(
      [&stored](LayoutMode mode) { stored.push_back(mode); });
  const ShellId phi = OpenWithInstance();
  gate_.open = false;
  EXPECT_TRUE(ShellKey(phi, 100, 'L', kC | kShellKeyShift));
  host_.RunTasks();
  EXPECT_TRUE(stored.empty());
  gate_.open = true;
  EXPECT_TRUE(ShellKey(phi, 100, 'L', kC | kShellKeyShift));
  host_.RunTasks();
  EXPECT_EQ(1u, stored.size());
}

TEST_F(AboutControllerTest, BrowserShortcutsDoNothingInTheAboutWindow) {
  OpenWithInstance();
  const ShellId about = AboutUp();
  for (const int32_t vk :
       {int32_t{'T'}, int32_t{'N'}, int32_t{'1'}, int32_t{'L'}, int32_t{'R'}}) {
    EXPECT_TRUE(ShellKey(about, 0, vk, kC)) << vk;
  }
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(about_.shell(), about);
}

TEST_F(AboutControllerTest, AnUnmappedKeyIsLeftToTheAboutPage) {
  OpenWithInstance();
  const ShellId about = AboutUp();
  EXPECT_FALSE(ShellKey(about, 0, 'A', kC));
  EXPECT_FALSE(ShellKey(about, 0, 0x1B, 0));  // Escape: the page's.
}

TEST_F(AboutControllerTest, TheAboutShellsEventsReachTheWindow) {
  OpenWithInstance();
  const ShellId about = AboutUp();
  const size_t posts = host_.posts.size();
  controller_.OnShellPageReady(about);
  ASSERT_EQ(host_.posts.size(), posts + 1);
  EXPECT_NE(host_.posts.back().json.find("about_state"), std::string::npos);
  controller_.OnShellPageMessage(
      about, R"({"v":1,"type":"about_open","text":"source"})");
  controller_.OnShellPageMessage(about, R"({"v":1,"type":"about_close"})");
  host_.RunTasks();
  EXPECT_EQ(actions_.links, std::vector<std::string>{"chrome://credits"});
  EXPECT_EQ(about_.shell(), 0);
}

TEST_F(AboutControllerTest, TheTitleBarsCloseClosesOnlyTheAboutWindow) {
  OpenWithInstance();
  const ShellId about = AboutUp();
  controller_.OnShellCloseRequested(about);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{about});
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_EQ(about_.shell(), 0);
}

TEST_F(AboutControllerTest, TheLastPhiWindowTakesTheAboutWindowAlong) {
  const ShellId phi = OpenWithInstance();
  const ShellId about = AboutUp();
  controller_.OnShellClosed(phi);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{about});
  EXPECT_EQ(about_.shell(), 0);
}

// An incognito window is a Phi window too (Windows
// phi_coordinator.cc:7484-7497): the About window goes with the
// LAST Phi window of either kind, in either order of closing.
TEST_F(AboutControllerTest,
       AnIncognitoWindowKeepsTheAboutWindowAfterTheNormal) {
  const ShellId phi = OpenWithInstance();
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  const ShellId about = AboutUp();
  controller_.OnShellClosed(phi);
  EXPECT_EQ(about_.shell(), about);
  controller_.OnShellClosed(incognito);
  EXPECT_EQ(host_.closes, std::vector<ShellId>{about});
  EXPECT_EQ(about_.shell(), 0);
}

TEST_F(AboutControllerTest, ANormalWindowKeepsTheAboutWindowAfterAnIncognito) {
  const ShellId phi = OpenWithInstance();
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  const ShellId about = AboutUp();
  controller_.OnShellClosed(incognito);
  EXPECT_EQ(about_.shell(), about);
  controller_.OnShellClosed(phi);
  EXPECT_EQ(about_.shell(), 0);
}

// The framework closed the window itself, outside the client's own close;
// the next Open makes a new one.
TEST_F(AboutControllerTest, AWindowTheFrameworkClosedIsForgottenAndOpensNew) {
  OpenWithInstance();
  const ShellId window = AboutUp();
  ASSERT_NE(window, 0);
  const int creates = host_.create_calls;
  controller_.OnShellClosed(window);
  EXPECT_EQ(about_.shell(), 0);
  about_.Open();
  EXPECT_EQ(host_.create_calls, creates + 1);
  EXPECT_NE(about_.shell(), 0);
  EXPECT_NE(about_.shell(), window);
}

TEST_F(AboutControllerTest, ASecondPhiWindowClosingLeavesItOpen) {
  OpenWithInstance();
  const ShellId second = framework_.ChromiumBrowser(200);
  ASSERT_NE(second, 0);
  const ShellId about = AboutUp();
  controller_.OnShellClosed(second);
  EXPECT_EQ(about_.shell(), about);
  EXPECT_TRUE(host_.closes.empty());
}

TEST_F(AboutControllerTest, SignOutsCloseAllTakesTheAboutWindowAlong) {
  const ShellId phi = OpenWithInstance();
  const ShellId about = AboutUp();
  controller_.CloseAllWindows();
  EXPECT_EQ(about_.shell(), 0);
  EXPECT_EQ(host_.closes, (std::vector<ShellId>{phi, about}));
}

// Both small windows can be open; each closes alone and Ctrl+, in the About
// window raises the settings window as everywhere.
TEST_F(AboutControllerTest, TheSettingsWindowAndTheAboutWindowAreIndependent) {
  OpenWithInstance();
  SettingsWindow settings(&host_);
  controller_.SetSettings(&settings);
  controller_.OpenAbout();
  const ShellId about = about_.shell();
  EXPECT_TRUE(ShellKey(about, 0, 0xBC, kC));  // Ctrl+,
  host_.RunTasks();
  EXPECT_NE(settings.shell(), 0);
  EXPECT_EQ(about_.shell(), about);
  controller_.CloseAllWindows();
  EXPECT_EQ(settings.shell(), 0);
  EXPECT_EQ(about_.shell(), 0);
  controller_.SetSettings(nullptr);
}

}  // namespace
}  // namespace phi_client
