// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Show History: Ctrl+H and the "..." menu's Show Full History row, as Mac's
// IDC_SHOW_HISTORY (CommandDispatcher.swift:174-185): an off-the-record
// Browser gets a tab opened; else the window's first tab on the visits
// route is made the active one; else a History tab is opened at the new-tab
// position (BrowserState.swift:5612-5623, :5646-5655). Driven through the
// controller's public interface with the fake framework.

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
using incognito_space_test::kCtrl;
using phi_framework::ShellId;

constexpr int32_t kVkH = 0x48;
constexpr char kOpened[] = "new_tab 100 'chrome://history'";

class ShowHistoryTest : public IncognitoSpaceTest {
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
  void CtrlH(ShellId shell, int64_t window) { Key(shell, window, kVkH, kCtrl); }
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

TEST_F(ShowHistoryTest, WithNoHistoryTabOneIsOpened) {
  const ShellId shell = StartQuiet();
  CtrlH(shell, 100);
  EXPECT_EQ(commands_.calls, Log{kOpened});
  EXPECT_EQ(Acts(), Log{});
}

// Left by the page (OnUnhandledPageKey): taken, so Chromium's own does not
// run.
TEST_F(ShowHistoryTest, TheKeyAPageLeftIsTaken) {
  StartQuiet();
  bool handled = false;
  controller_.OnPageKey(100, kVkH, /*ctrl=*/true, false, false, &handled);
  host_.RunTasks();
  EXPECT_TRUE(handled);
  EXPECT_EQ(commands_.calls, Log{kOpened});
}

// BrowserState.swift:5646-5649: at the top when new tabs go there.
TEST_F(ShowHistoryTest, AtTheTopTheNewTabIsPlacedFirst) {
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
  Forget();
  CtrlH(shell, 100);
  EXPECT_EQ(Acts(), (Log{"open 100 chrome://history", "place 100 9000 1"}));
  EXPECT_EQ(commands_.calls, Log{});
}

TEST_F(ShowHistoryTest, AHistoryTabIsMadeActive) {
  const ShellId shell = StartQuiet();
  Shows(100, 1, "chrome://history/");
  CtrlH(shell, 100);
  EXPECT_EQ(Acts(), Log{"activate 100 2"});
  EXPECT_EQ(commands_.calls, Log{});
}

// Mac's first(where:).
TEST_F(ShowHistoryTest, OfTwoHistoryTabsTheFirstOfTheStripIsMadeActive) {
  const ShellId shell = StartQuiet();
  Shows(100, 1, "chrome://history/?q=a");
  Shows(100, 2, "chrome://history/");
  CtrlH(shell, 100);
  EXPECT_EQ(Acts(), Log{"activate 100 2"});
}

// The address the tab is showing counts, before its navigation commits
// (Mac's tab.url).
TEST_F(ShowHistoryTest, ATabStillLoadingHistoryCounts) {
  const ShellId shell = StartQuiet();
  tabs_.windows[100].items[2].visible_url = "chrome://history/";
  CtrlH(shell, 100);
  EXPECT_EQ(Acts(), Log{"activate 100 3"});
}

// Mac: == .visits.
TEST_F(ShowHistoryTest, AnArchivedTabsPageDoesNotCount) {
  const ShellId shell = StartQuiet();
  Shows(100, 1, "chrome://history/archived");
  CtrlH(shell, 100);
  EXPECT_EQ(commands_.calls, Log{kOpened});
  EXPECT_EQ(Acts(), Log{});
}

TEST_F(ShowHistoryTest, AnEmptyBrowserGetsANewTab) {
  const ShellId shell = StartQuiet();
  tabs_.windows[100] = TabsSnapshot();
  ViewOf view(100, tabs_.windows[100]);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kTabs);
  host_.RunTasks();
  Forget();
  CtrlH(shell, 100);
  EXPECT_EQ(commands_.calls, Log{kOpened});
}

// The "..." menu's row is the same command.
TEST_F(ShowHistoryTest, TheMenuRowOpensAHistoryTab) {
  const ShellId shell = StartQuiet();
  OpenAppMenu(shell);
  ChooseIn(shell, "app_show_history");
  EXPECT_EQ(commands_.calls.back(), kOpened);
  EXPECT_EQ(tabs_.CountCalls("activate"), 0);
}

TEST_F(ShowHistoryTest, TheMenuRowMakesAHistoryTabActive) {
  const ShellId shell = StartQuiet();
  Shows(100, 2, "chrome://history/");
  OpenAppMenu(shell);
  Forget();
  ChooseIn(shell, "app_show_history");
  EXPECT_EQ(Acts(), Log{"activate 100 3"});
  EXPECT_EQ(commands_.calls, Log{});
}

// Mac :177-179: off the record a tab is opened, whatever the strip holds, and
// Chromium takes it where it takes a typed chrome://history. Chromium's own
// History command never runs there (it aborts in an Incognito Space).
TEST_F(ShowHistoryTest, AnIncognitoWindowOpensATab) {
  Start();
  tabs_.windows[300] = ThreeTabs();
  Shows(300, 1, "chrome://history/");
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  host_.RunTasks();
  controller_.OnShellPageReady(incognito);
  host_.RunTasks();
  Forget();
  CtrlH(incognito, 300);
  EXPECT_EQ(commands_.calls, Log{"new_tab 300 'chrome://history'"});
  EXPECT_EQ(Acts(), Log{});
}

TEST_F(ShowHistoryTest, AnIncognitoSpaceOpensATab) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  Shows(200, 1, "chrome://history/");
  Forget();
  CtrlH(shell, 200);
  EXPECT_EQ(commands_.calls, Log{"new_tab 200 'chrome://history'"});
  EXPECT_EQ(Acts(), Log{});
}

// A plain open, not the new-tab position (Mac openTab, BrowserState.swift:
// 6909-6914).
TEST_F(ShowHistoryTest, OffTheRecordTheTabIsNotPlacedAtTheTop) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  controller_.SetNewTabsAtTop(true);
  Forget();
  CtrlH(shell, 200);
  EXPECT_EQ(commands_.calls, Log{"new_tab 200 'chrome://history'"});
  EXPECT_EQ(Acts(), Log{});
}

// A web page's popup is a Browser of its own that no Phi window holds. Off
// the record its Ctrl+H must not reach Chromium's accelerator either.
TEST_F(ShowHistoryTest, AnOffTheRecordPopupsKeyIsTakenAndOpensATab) {
  StartQuiet();
  controller_.OnBrowserWindowCreated(500, phi_framework::WindowKind::kPopup, 0,
                                     "Default", /*off_the_record=*/true);
  host_.RunTasks();
  Forget();
  bool handled = false;
  controller_.OnPageKey(500, kVkH, /*ctrl=*/true, false, false, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(commands_.calls, Log{});  // From a later task.
  host_.RunTasks();
  EXPECT_EQ(commands_.calls, Log{"new_tab 500 'chrome://history'"});
}

TEST_F(ShowHistoryTest, ARegularPopupsKeyIsLeftToChromium) {
  StartQuiet();
  controller_.OnBrowserWindowCreated(500, phi_framework::WindowKind::kPopup, 0,
                                     "Default", /*off_the_record=*/false);
  host_.RunTasks();
  Forget();
  bool handled = false;
  controller_.OnPageKey(500, kVkH, /*ctrl=*/true, false, false, &handled);
  host_.RunTasks();
  EXPECT_FALSE(handled);
  EXPECT_EQ(commands_.calls, Log{});
}

// --- History > View Archive (AppController+Menu.swift:681-694, :1477-1481)

// A plain open of a new foreground tab, even when the page is open already
// and when new tabs go to the top.
TEST_F(ShowHistoryTest, ViewArchiveOpensANewTabEveryTime) {
  const ShellId shell = Start();
  Shows(100, 1, "chrome://history/archived");
  controller_.SetNewTabsAtTop(true);
  OpenAppMenu(shell);
  Forget();
  ChooseIn(shell, "app_view_archive");
  EXPECT_EQ(Acts(), Log{"open 100 chrome://history/archived"});
  EXPECT_EQ(commands_.calls, Log{});
}

// :1479: nothing off the record, also should a row reach it.
TEST_F(ShowHistoryTest, ViewArchiveDoesNothingInAnIncognitoSpace) {
  const ShellId shell = Start();
  NewIncognitoSpace(shell, 100);
  Arrives(200);
  OpenAppMenu(shell);
  EXPECT_FALSE(HasItem(LastMenu(shell), "app_view_archive"));
  Forget();
  ChooseIn(shell, "app_view_archive");
  EXPECT_EQ(Acts(), Log{});
  EXPECT_EQ(commands_.calls, Log{});
}

}  // namespace
}  // namespace phi_client
