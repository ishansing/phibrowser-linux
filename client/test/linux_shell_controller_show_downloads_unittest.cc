// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Show Downloads: the "..." menu's Downloads row, as Mac's
// IDC_SHOW_DOWNLOADS (CommandDispatcher.swift:186-198): the window's first
// tab on the downloads route is made the active one; else, over a new tab or
// blank page, Chromium's command shows the page in place; else a downloads
// tab is opened at the new-tab position. An off-the-record Browser keeps
// Chromium's command. Driven through the controller's public interface with
// the fake framework; the popup's footer and the profile menu's row are in
// linux_shell_controller_downloads_unittest.cc and
// linux_shell_controller_menus_unittest.cc.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;

constexpr char kOpened[] = "new_tab 100 'chrome://downloads'";
constexpr char kChromiums[] = "exec 100 40012";

class ShowDownloadsTest : public IncognitoSpaceTest {
 protected:
  // Starts the first window and forgets the start's calls.
  ShellId StartQuiet() {
    const ShellId shell = Start();
    Forget();
    return shell;
  }
  void Forget() {
    tabs_.calls.clear();
    commands_.calls.clear();
  }
  // The tab at `index` of `window`'s strip shows `url`.
  void Shows(int64_t window, size_t index, const char* url) {
    tabs_.windows[window].items[index].url = url;
    tabs_.windows[window].items[index].visible_url = url;
  }
  void ChooseDownloads(ShellId shell) {
    OpenAppMenu(shell);
    Forget();
    ChooseIn(shell, "app_downloads");
  }
  // The backend calls that change something.
  std::vector<std::string> Acts() const {
    std::vector<std::string> acts;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("activate ", 0) == 0 || call.rfind("open", 0) == 0 ||
          call.rfind("place ", 0) == 0) {
        acts.push_back(call);
      }
    }
    return acts;
  }
  using Log = std::vector<std::string>;
};

TEST_F(ShowDownloadsTest, WithNoDownloadsTabOneIsOpened) {
  const ShellId shell = StartQuiet();
  ChooseDownloads(shell);
  EXPECT_EQ(commands_.calls, Log{kOpened});
  EXPECT_EQ(Acts(), Log{});
}

// CommandDispatcher.swift:197, createTabAtNewTabPosition.
TEST_F(ShowDownloadsTest, AtTheTopTheNewTabIsPlacedFirst) {
  const ShellId shell = Start();
  // The framework appends a tab it opens, active, before the call returns.
  tabs_.on_call = [this](const std::string& call) {
    if (call.rfind("open ", 0) != 0) {
      return;
    }
    TabItem tab;
    tab.id = tabs_.next_opened;
    tab.active = true;
    for (TabItem& item : tabs_.windows[100].items) {
      item.active = false;
    }
    tabs_.windows[100].items.push_back(tab);
  };
  controller_.SetNewTabsAtTop(true);
  ChooseDownloads(shell);
  EXPECT_EQ(Acts(), (Log{"open 100 chrome://downloads", "place 100 9000 1"}));
  EXPECT_EQ(commands_.calls, Log{});
}

// CommandDispatcher.swift:188-190.
TEST_F(ShowDownloadsTest, ADownloadsTabIsMadeActive) {
  const ShellId shell = StartQuiet();
  Shows(100, 1, "chrome://downloads/");
  ChooseDownloads(shell);
  EXPECT_EQ(Acts(), Log{"activate 100 2"});
  EXPECT_EQ(commands_.calls, Log{});
}

// Mac's first(where:).
TEST_F(ShowDownloadsTest, OfTwoDownloadsTabsTheFirstOfTheStripIsMadeActive) {
  const ShellId shell = StartQuiet();
  Shows(100, 1, "chrome://downloads/?q=a");
  Shows(100, 2, "chrome://downloads/");
  ChooseDownloads(shell);
  EXPECT_EQ(Acts(), Log{"activate 100 2"});
}

// Mac isDownloadsURL (:80-83): any path, the scheme and host in any case;
// and the address a tab is showing counts before its navigation commits.
TEST_F(ShowDownloadsTest, ADownloadsTabWithAPathOrStillLoadingCounts) {
  const ShellId shell = StartQuiet();
  tabs_.windows[100].items[2].visible_url = "CHROME://Downloads/some/path";
  ChooseDownloads(shell);
  EXPECT_EQ(Acts(), Log{"activate 100 3"});
}

// :192-196: over a stranded new tab or a blank page the command is
// Chromium's, which shows the page in place (an empty address gets a tab of
// Chromium's own, singleton_tabs.cc).
TEST_F(ShowDownloadsTest, OverANewTabOrBlankPageChromiumShowsIt) {
  const ShellId shell = StartQuiet();
  for (const char* url : {"chrome://newtab/", "about:blank", ""}) {
    Shows(100, 0, url);
    ChooseDownloads(shell);
    EXPECT_EQ(commands_.calls, Log{kChromiums}) << url;
    EXPECT_EQ(Acts(), Log{}) << url;
  }
}

// The order of Mac's branches: an open downloads tab wins over a new tab.
TEST_F(ShowDownloadsTest, ADownloadsTabWinsOverAnActiveNewTab) {
  const ShellId shell = StartQuiet();
  Shows(100, 0, "chrome://newtab/");
  Shows(100, 2, "chrome://downloads/");
  ChooseDownloads(shell);
  EXPECT_EQ(Acts(), Log{"activate 100 3"});
  EXPECT_EQ(commands_.calls, Log{});
}

TEST_F(ShowDownloadsTest, ABrowserWithNoTabGetsANewOne) {
  const ShellId shell = StartQuiet();
  tabs_.windows[100] = TabsSnapshot();
  ViewOf view(100, tabs_.windows[100]);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kTabs);
  host_.RunTasks();
  ChooseDownloads(shell);
  EXPECT_EQ(commands_.calls, Log{kOpened});
}

// Linux-differs: off the record Chromium's own command runs, which shows
// its downloads page there; whatever the strip holds.
TEST_F(ShowDownloadsTest, AnIncognitoWindowKeepsChromiumsCommand) {
  Start();
  tabs_.windows[300] = ThreeTabs();
  Shows(300, 1, "chrome://downloads/");
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  host_.RunTasks();
  controller_.OnOverlayReady(incognito);
  controller_.OnShellPageReady(incognito);
  host_.RunTasks();
  ChooseDownloads(incognito);
  EXPECT_EQ(commands_.calls, Log{"exec 300 40012"});
  EXPECT_EQ(Acts(), Log{});
}

TEST_F(ShowDownloadsTest, AnIncognitoSpaceKeepsChromiumsCommand) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  Shows(200, 1, "chrome://downloads/");
  ChooseDownloads(shell);
  EXPECT_EQ(commands_.calls, Log{"exec 200 40012"});
  EXPECT_EQ(Acts(), Log{});
}

}  // namespace
}  // namespace phi_client
