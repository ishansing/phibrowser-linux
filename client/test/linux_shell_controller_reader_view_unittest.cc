// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Reader View in the shell controller: the shortcut and the
// "..." menu's row, the panel Browser's arrival and its snapshots, the keys
// pressed in the panel, the sidebar rows of a window that briefly holds the
// reader page, and the delegate's hand-over of the extension's reports and
// the panel's announcement. Driven through the controller's and the
// delegate's public interface with the fake shell host (its panel calls,
// shell header rule 57).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/client_delegate.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/reader_channel.h"
#include "client/shortcut_table.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int32_t kVkR = 0x52;
constexpr int64_t kBrowser = 100;
constexpr int64_t kPanel = 900;
constexpr int64_t kIncognito = 300;

class ReaderViewControllerTest : public testing::Test {
 protected:
  ReaderViewControllerTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetReaderPorts(
        [this](const std::string& type, const std::string& payload) {
          broadcasts_.push_back(type + " " + payload);
          return broadcast_ok_;
        },
        [this] { return now_ms_; },
        [this](int64_t window) {
          closed_.push_back(window);
          if (close_reenters_) {
            controller_.OnBrowserWindowClosing(window);
          }
        });
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100 (tabs 1-3,
  // tab 1 active).
  ShellId Start() {
    tabs_.windows[kBrowser] = ThreeTabs();
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell);
    framework_.ChromiumBrowser(kBrowser);
    host_.RunTasks();
    return shell;
  }
  // An incognito Phi window with Browser kIncognito (tab 31, an article);
  // its shell.
  ShellId StartIncognito() {
    TabsSnapshot one;
    TabItem tab;
    tab.id = 31;
    tab.url = "http://127.0.0.1/article";
    tab.active = true;
    one.items = {tab};
    tabs_.windows[kIncognito] = one;
    const ShellId incognito = framework_.IncognitoBrowser(kIncognito);
    host_.RunTasks();
    controller_.OnOverlayReady(incognito);
    return incognito;
  }
  // Whether `shell`'s overlay was told "Reader View is unavailable".
  bool SaidUnavailable(ShellId shell) const {
    for (const auto& post : port_.posts) {
      if (post.shell == shell &&
          post.json.find("Reader View is unavailable on this page") !=
              std::string::npos) {
        return true;
      }
    }
    return false;
  }
  // Ctrl+Alt+R left by the page of `window` (OnUnhandledPageKey).
  bool PageKey(int64_t window) {
    bool handled = false;
    controller_.OnPageKey(window, kVkR, /*ctrl=*/true, /*shift=*/false,
                          /*alt=*/true, &handled);
    host_.RunTasks();
    return handled;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  std::string LastOpen(ShellId shell, const char* kind) {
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
  void OpenAppMenu(ShellId shell) {
    Page(shell,
         "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
         "\"height\":24}");
  }
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    ASSERT_NE(OverlayId(open), 0u);
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(OverlayId(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  // The JSON of `id`'s row in a menu's JSON, "" when it is not there.
  static std::string Row(const std::string& menu, const std::string& id) {
    return OverlayMenuRow(menu, id);
  }
  // A snapshot of `window`: `snapshot`, with tab `reader` marked as the
  // reader page of `origin` (0: none marked).
  void Change(int64_t window,
              const TabsSnapshot& snapshot,
              int32_t reader = 0,
              int32_t origin = 0) {
    ViewOf view(window, snapshot);
    if (reader != 0) {
      view.MarkReader(reader, origin);
    }
    controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
    host_.RunTasks();
  }
  // The panel Browser's snapshot: the reader page (tab 50) of `origin`, or
  // (0) the new tab page Chromium leaves when it goes.
  void PanelChange(int32_t origin) {
    TabsSnapshot panel;
    TabItem tab;
    tab.id = origin != 0 ? 50 : 51;
    tab.url = origin != 0 ? "chrome-extension://x/reader.html#tab=1"
                          : "chrome://newtab/";
    tab.active = true;
    panel.items = {tab};
    Change(kPanel, panel, origin != 0 ? 50 : 0, origin);
  }
  // The framework moved the reader page of tab 1 into panel 900.
  void Arrive() {
    controller_.OnReaderPanelCreated(kPanel, kBrowser, 1);
    PanelChange(1);
  }
  // A request for tab 1 and its panel shown.
  void OpenReader() {
    ASSERT_TRUE(PageKey(kBrowser));
    Arrive();
  }

  // A reserved chord pressed with the keyboard in the panel (OnShellKey
  // with the panel Browser's id, shell header rule 57).
  bool PanelShellKey(ShellId shell, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, kPanel, vk, modifiers, &handled);
    host_.RunTasks();
    return handled;
  }
  // A chord the reader page left (OnUnhandledPageKey with the panel's id).
  bool PanelPageKey(int32_t vk, bool ctrl, bool shift, bool alt) {
    bool handled = false;
    controller_.OnPageKey(kPanel, vk, ctrl, shift, alt, &handled);
    host_.RunTasks();
    return handled;
  }
  // Tabs 1-3 with `active` the active one.
  static TabsSnapshot ActiveTab(int32_t active) {
    TabsSnapshot snapshot = ThreeTabs();
    for (TabItem& item : snapshot.items) {
      item.active = item.id == active;
    }
    return snapshot;
  }
  size_t Calls(const std::string& call) const {
    size_t n = 0;
    for (const std::string& made : commands_.calls) {
      n += made == call ? 1 : 0;
    }
    return n;
  }
  std::string Show(ShellId shell, const char* focus) const {
    return "show:" + std::to_string(shell) + ":900:" + focus;
  }

  // The panel's snapshot after a link in the reader page: its tab 50 shows
  // `url` and is no reader page any more.
  void PanelFollowsLink(const std::string& url) {
    TabsSnapshot panel;
    TabItem tab;
    tab.id = 50;
    tab.url = url;
    tab.active = true;
    panel.items = {tab};
    Change(kPanel, panel);
  }
  // Alt+Left (Back) or Alt+Right (Forward) left by the page of `window`.
  bool AltArrow(int64_t window, bool back) {
    bool handled = false;
    controller_.OnPageKey(window, back ? 0x25 : 0x27, false, false,
                          /*alt=*/true, &handled);
    host_.RunTasks();
    return handled;
  }
  // The address bar's input panel opened and `members` submitted in it.
  void SubmitAddress(ShellId shell, const std::string& members) {
    Page(shell,
         "{\"v\":1,\"type\":\"address_panel\",\"text\":\"\",\"x\":10,"
         "\"y\":10,\"width\":200}");
    const std::string open = LastOpen(shell, "input");
    ASSERT_FALSE(open.empty());
    ASSERT_NE(OverlayId(open), 0u);
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"button\",\"id\":" +
                std::to_string(OverlayId(open)) + ",\"button\":\"submit\"" +
                members + "}")
                   .c_str());
    host_.RunTasks();
  }
  size_t TabCalls(const std::string& call) const {
    size_t n = 0;
    for (const std::string& made : tabs_.calls) {
      n += made == call ? 1 : 0;
    }
    return n;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  std::vector<std::string> broadcasts_;
  std::vector<int64_t> closed_;
  bool broadcast_ok_ = true;
  bool close_reenters_ = false;
  int64_t now_ms_ = 5000;
};

// Rule 2: Ctrl+Alt+R left by the page asks the extension for the focused
// tab, and the preparing notice shows.
TEST_F(ReaderViewControllerTest, TheShortcutAsksForTheFocusedTab) {
  const ShellId shell = Start();
  EXPECT_TRUE(PageKey(kBrowser));
  EXPECT_EQ(broadcasts_,
            (std::vector<std::string>{R"(reader.open {"tabId":1})"}));
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 1u);
}

// Rule 1: the menu row runs the same.
TEST_F(ReaderViewControllerTest, TheMenuRowAsksForTheFocusedTab) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_toggle_reader");
  EXPECT_EQ(broadcasts_,
            (std::vector<std::string>{R"(reader.open {"tabId":1})"}));
}

// Rule 1: the row is ticked while the extension reports Reader active for
// the focused tab.
TEST_F(ReaderViewControllerTest, TheMenuRowIsTickedWhileReaderIsActive) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  EXPECT_EQ(Row(LastOpen(shell, "menu"), "app_toggle_reader")
                .find("\"checked\":true"),
            std::string::npos);
  controller_.OnReaderState(R"({"tabId":1,"active":true})");
  OpenAppMenu(shell);
  EXPECT_NE(Row(LastOpen(shell, "menu"), "app_toggle_reader")
                .find("\"checked\":true"),
            std::string::npos);
}

// In an incognito Phi window the shortcut asks nothing and
// says at once that Reader View is unavailable.
TEST_F(ReaderViewControllerTest, AnIncognitoWindowAsksNothing) {
  Start();
  const ShellId incognito = StartIncognito();
  ASSERT_NE(incognito, 0);
  EXPECT_TRUE(PageKey(kIncognito));
  EXPECT_TRUE(broadcasts_.empty());
  EXPECT_TRUE(SaidUnavailable(incognito));
}

// Rule 6: a refusal replaces the preparing notice with its own.
TEST_F(ReaderViewControllerTest, ARefusalShowsItsNotice) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  controller_.OnReaderState(
      R"({"tabId":1,"active":false,"error":"no_article_detected"})");
  host_.RunTasks();
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 1u);
  bool said = false;
  for (const auto& post : port_.posts) {
    said = said ||
           post.json.find("No article found on this page") != std::string::npos;
  }
  EXPECT_TRUE(said);
}

// Rule 7: the panel is shown on its first snapshot holding the reader page
// (shell header rule 57: not inside OnBrowserWindowCreated), with the
// keyboard: tab 1 is the focused tab. The notice goes.
TEST_F(ReaderViewControllerTest, ThePanelIsShownOnItsFirstSnapshot) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  controller_.OnReaderPanelCreated(kPanel, kBrowser, 1);
  EXPECT_TRUE(host_.panel_log.empty());
  PanelChange(1);
  EXPECT_EQ(host_.panel_log,
            (std::vector<std::string>{"show:" + std::to_string(shell) +
                                      ":900:focus"}));
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 0u);
  EXPECT_TRUE(closed_.empty());
}

// Rule 9: over a tab that is not the focused one, without the keyboard.
TEST_F(ReaderViewControllerTest, ThePanelOverAnUnfocusedTabLeavesTheKeyboard) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  TabsSnapshot moved = ThreeTabs();
  moved.items[0].active = false;
  moved.items[1].active = true;
  Change(kBrowser, moved);
  Arrive();
  EXPECT_EQ(host_.panel_log,
            (std::vector<std::string>{"show:" + std::to_string(shell) +
                                      ":900:nofocus"}));
}

// A panel nobody asked for is closed (rule 7, BS:5079-5087).
TEST_F(ReaderViewControllerTest, APanelNobodyAskedForIsClosed) {
  Start();
  Arrive();
  EXPECT_TRUE(host_.panel_log.empty());
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
}

// The shell refusing to show it: nothing is closed.
TEST_F(ReaderViewControllerTest, AShowTheShellRefusedClosesNothing) {
  Start();
  host_.show_panel_result = false;
  PageKey(kBrowser);
  Arrive();
  EXPECT_EQ(host_.panel_log.size(), 1u);
  EXPECT_TRUE(closed_.empty());
}

// The framework calling back from inside ShowPanel (the panel Browser
// closed meanwhile): forgotten, and the next press asks again.
TEST_F(ReaderViewControllerTest, APanelClosedInsideItsShowIsForgotten) {
  Start();
  PageKey(kBrowser);
  host_.on_show_panel = [this](ShellId, int64_t panel) {
    controller_.OnBrowserWindowClosing(panel);
  };
  Arrive();
  host_.on_show_panel = nullptr;
  PageKey(kBrowser);
  EXPECT_EQ(broadcasts_.size(), 2u);
  EXPECT_TRUE(closed_.empty());
}

// Rule 9 (RP:394-398): Ctrl+Alt+R pressed in the reader page reaches the
// client with the panel's id; it closes the reader and the keyboard goes
// back to the page.
TEST_F(ReaderViewControllerTest, TheShortcutInThePanelClosesTheReader) {
  const ShellId shell = Start();
  OpenReader();
  host_.panel_log.clear();
  host_.focus_log.clear();
  EXPECT_TRUE(PageKey(kPanel));
  EXPECT_EQ(
      host_.panel_log,
      (std::vector<std::string>{"hide:" + std::to_string(shell) + ":900"}));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_EQ(broadcasts_.size(), 1u);
}

// A key of no client command left by the reader page (Ctrl+F) goes on to
// Chromium in the panel Browser: the reader page's own find (rule 19).
TEST_F(ReaderViewControllerTest, AnUnmappedKeyOfThePanelIsLeft) {
  Start();
  OpenReader();
  bool handled = false;
  controller_.OnPageKey(kPanel, 0x46, /*ctrl=*/true, false, false, &handled);
  host_.RunTasks();
  EXPECT_FALSE(handled);
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(commands_.calls.empty());
}

// Rule 3: the shortcut on the origin's page with the reader open closes it.
TEST_F(ReaderViewControllerTest, TheShortcutOnTheOriginClosesItsReader) {
  Start();
  OpenReader();
  PageKey(kBrowser);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(broadcasts_.size(), 1u);
}

// Rule 11: the reader page closed itself: the panel Browser is closed.
TEST_F(ReaderViewControllerTest, TheReaderPageLeavingClosesThePanel) {
  Start();
  OpenReader();
  host_.focus_log.clear();
  PanelChange(0);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
}

// The origin tab closes while the request waits.
TEST_F(ReaderViewControllerTest, TheOriginTabClosingDropsTheNotice) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  TabsSnapshot two = ThreeTabs();
  two.items.erase(two.items.begin());
  two.items[0].active = true;
  Change(kBrowser, two);
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 0u);
}

// The origin's Browser closes while the request waits.
TEST_F(ReaderViewControllerTest, TheOriginBrowserClosingDropsTheNotice) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  controller_.OnBrowserWindowClosing(kBrowser);
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 0u);
}

// The requests age by the monotonic clock the delegate gives, not
// by the controller's wall clock.
TEST_F(ReaderViewControllerTest, RequestsAgeByTheMonotonicClock) {
  Start();
  int64_t wall = 1'700'000'000'000;
  controller_.SetClock([&wall] { return wall; });
  PageKey(kBrowser);
  wall += 3'600'000;  // The system time moved an hour on.
  PageKey(kBrowser);
  EXPECT_EQ(broadcasts_.size(), 1u);
  now_ms_ += 30000;
  PageKey(kBrowser);
  EXPECT_EQ(broadcasts_.size(), 2u);
}

// Rule 8 (phi_framework_impl.cc:986-991): the snapshot taken while the
// reader page is still in the origin's strip, active, gives it no row; the
// origin stays the selected row and the address row keeps the origin's.
TEST_F(ReaderViewControllerTest,
       TheReaderPageIsNoRowAndTheOriginStaysSelected) {
  Start();
  host_.posts.clear();
  TabsSnapshot with_reader = ThreeTabs();
  with_reader.items[0].active = false;
  TabItem reader;
  reader.id = 50;
  reader.url = "chrome-extension://x/reader.html#tab=1";
  reader.active = true;
  with_reader.items.push_back(reader);
  with_reader.nav.url = reader.url;
  Change(kBrowser, with_reader, 50, 1);
  // Nothing the page shows changed: no row, the same selection and address.
  EXPECT_TRUE(host_.posts.empty());
  for (const auto& post : host_.posts) {
    EXPECT_EQ(post.json.find("reader.html"), std::string::npos) << post.json;
    EXPECT_EQ(post.json.find("\"id\":50"), std::string::npos) << post.json;
  }
}

// --- The reader follows its origin tab ------------------------------------

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kShift = phi_framework::kShellKeyShift;

// Rule 10 (Mac SpaceSessionController.swift:810-838): another tab made the
// active one leaves the panel to the framework (it hides it); the origin
// made the active one again shows it, with the keyboard.
TEST_F(ReaderViewControllerTest, SwitchingBackToTheOriginShowsItsReader) {
  const ShellId shell = Start();
  OpenReader();
  host_.panel_log.clear();
  Change(kBrowser, ActiveTab(2));
  EXPECT_TRUE(host_.panel_log.empty());
  Change(kBrowser, ActiveTab(1));
  EXPECT_EQ(host_.panel_log, (std::vector<std::string>{Show(shell, "focus")}));
  // Later snapshots of the same focus show nothing again.
  Change(kBrowser, ActiveTab(1));
  EXPECT_EQ(host_.panel_log.size(), 1u);
}

// A panel refused at its arrival (the user had switched away)
// is shown when its tab is the focused one again.
TEST_F(ReaderViewControllerTest, ARefusedPanelIsShownWhenItsTabIsBack) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  Change(kBrowser, ActiveTab(2));
  host_.show_panel_result = false;
  Arrive();
  host_.show_panel_result = true;
  host_.panel_log.clear();
  Change(kBrowser, ActiveTab(1));
  EXPECT_EQ(host_.panel_log, (std::vector<std::string>{Show(shell, "focus")}));
  EXPECT_TRUE(closed_.empty());
}

// Over a Space switch (Mac :1197-1205): the origin's instance presented
// again shows its reader.
TEST_F(ReaderViewControllerTest, SwitchingBackToTheSpaceShowsItsReader) {
  source_.spaces.push_back(StyledSpace("s2"));
  const ShellId shell = Start();
  OpenReader();
  host_.panel_log.clear();
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  host_.RunTasks();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell], 200);
  EXPECT_TRUE(host_.panel_log.empty());
  controller_.OnShellKey(shell, 200, 0x31, kCtrl, &handled);  // Ctrl+1.
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell], kBrowser);
  // The switch gives the keyboard to the presented page first, then the
  // reader takes it (Mac SpaceSessionController.swift:1183-1191:
  // restoreFocusAfterPresentation, then reshowOverlayPanelsAfterPresent).
  EXPECT_EQ(host_.panel_log, (std::vector<std::string>{
                                 Show(shell, "focus"),
                                 "focus:" + std::to_string(shell) + ":900"}));
}

// Rule 8 (Mac BrowserState.swift:4891-4894): the origin a pane of the
// focused tab's split is shown too, without the keyboard.
TEST_F(ReaderViewControllerTest, AnOriginInTheFocusedSplitIsShown) {
  const ShellId shell = Start();
  OpenReader();
  Change(kBrowser, ActiveTab(3));
  host_.panel_log.clear();
  TabsSnapshot split = ActiveTab(2);
  split.items[0].split_id = "sp";
  split.items[1].split_id = "sp";
  TabSplit pair;
  pair.id = "sp";
  pair.tabs = {1, 2};
  split.splits = {pair};
  Change(kBrowser, split);
  EXPECT_EQ(host_.panel_log,
            (std::vector<std::string>{Show(shell, "nofocus")}));
}

// Rule 11 (Mac BrowserState.swift:4771-4792, :6225-6231): the origin tab
// closes (or leaves the Browser): its reader closes.
TEST_F(ReaderViewControllerTest, TheOriginTabClosingClosesItsReader) {
  const ShellId shell = Start();
  OpenReader();
  host_.panel_log.clear();
  TabsSnapshot two = ThreeTabs();
  two.items.erase(two.items.begin());
  two.items[0].active = true;
  Change(kBrowser, two);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(
      host_.panel_log,
      (std::vector<std::string>{"hide:" + std::to_string(shell) + ":900"}));
}

// The same in a Space the window does not present (its
// Browser's snapshot), for an open reader and for a waiting request.
TEST_F(ReaderViewControllerTest, AnOriginClosingInAnotherSpaceIsSeen) {
  source_.spaces.push_back(StyledSpace("s2"));
  const ShellId shell = Start();
  OpenReader();
  Change(kBrowser, ActiveTab(2));
  PageKey(kBrowser);  // A request for tab 2.
  ASSERT_EQ(controller_.overlay().NoticeCount(shell), 1u);
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  host_.RunTasks();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell], 200);
  TabsSnapshot left;
  left.items = {ThreeTabs().items[2]};
  left.items[0].active = true;
  Change(kBrowser, left);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 0u);
}

// Mac teardownReaderOverlayForWindowClose: the origin's Browser closing
// drops the records; the framework closes the panel Browser itself.
TEST_F(ReaderViewControllerTest, TheOriginBrowserClosingForgetsItsReader) {
  Start();
  OpenReader();
  controller_.OnBrowserWindowClosing(kBrowser);
  host_.RunTasks();
  EXPECT_TRUE(closed_.empty());
  EXPECT_FALSE(controller_.reader_view().IsPanel(kPanel));
}

// Rule 9 (RP:383-386): Ctrl+W in the reader page (a reserved chord: it
// reaches OnShellKey with the panel's id) closes the reader only.
TEST_F(ReaderViewControllerTest, CtrlWInThePanelClosesOnlyTheReader) {
  const ShellId shell = Start();
  OpenReader();
  host_.focus_log.clear();
  EXPECT_TRUE(PanelShellKey(shell, 0x57, kCtrl));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
}

// Rule 9 (RP:394-398): Back and Forward in the reader page close the reader
// and do not navigate.
TEST_F(ReaderViewControllerTest, BackAndForwardInThePanelCloseTheReader) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(0x25, false, false, /*alt=*/true));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(ReaderViewControllerTest, ForwardInThePanelClosesTheReader) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(0x27, false, false, /*alt=*/true));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_TRUE(commands_.calls.empty());
}

// Rule 9 (RP:400-403): Ctrl+L goes to the address bar; the reader stays.
TEST_F(ReaderViewControllerTest, CtrlLInThePanelFocusesTheAddressBar) {
  const ShellId shell = Start();
  OpenReader();
  host_.focus_log.clear();
  host_.posts.clear();
  EXPECT_TRUE(PanelPageKey(0x4C, true, false, false));
  ASSERT_FALSE(host_.focus_log.empty());
  EXPECT_EQ(host_.focus_log[0], "shell-page");
  bool told = false;
  for (const auto& post : host_.posts) {
    told = told || (post.shell == shell &&
                    post.json.find("focus_address_bar") != std::string::npos);
  }
  EXPECT_TRUE(told);
  EXPECT_TRUE(closed_.empty());
}

// The other reserved chords act as on the origin's page (Mac: "other
// unmatched keys keep their normal routing", RP:379-381): Ctrl+T opens a
// tab in the origin's Browser, never in the panel's.
TEST_F(ReaderViewControllerTest, CtrlTInThePanelOpensATabInTheOrigin) {
  const ShellId shell = Start();
  OpenReader();
  EXPECT_TRUE(PanelShellKey(shell, 0x54, kCtrl));
  EXPECT_EQ(Calls("new_tab 100 ''"), 1u);
  EXPECT_TRUE(closed_.empty());
}

TEST_F(ReaderViewControllerTest, CtrlShiftNInThePanelRunsOnTheOrigin) {
  const ShellId shell = Start();
  OpenReader();
  EXPECT_TRUE(PanelShellKey(shell, 0x4E, kCtrl | kShift));
  EXPECT_EQ(Calls("exec 100 34001"), 1u);
}

// A Linux choice: Ctrl+R in the reader page reloads the reader
// page; the developer tools keys open them on it.
TEST_F(ReaderViewControllerTest, PageCommandKeysInThePanelActOnIt) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(0x52, true, false, false));
  EXPECT_EQ(Calls("reload 900"), 1u);
  EXPECT_TRUE(PanelPageKey(0x7B, false, false, false));
  EXPECT_EQ(Calls("exec 900 40237"), 1u);
  EXPECT_TRUE(closed_.empty());
}

// With the focused tab's reader open the menu's Chromium
// page commands act on the reader page; the others stay on the Browser.
TEST_F(ReaderViewControllerTest, TheMenusPageCommandsActOnTheReader) {
  const ShellId shell = Start();
  OpenReader();
  OpenAppMenu(shell);
  Choose(shell, "app_find");
  EXPECT_EQ(Calls("exec 900 37000"), 1u);
  OpenAppMenu(shell);
  Choose(shell, "app_print");
  EXPECT_EQ(Calls("exec 900 35003"), 1u);
  OpenAppMenu(shell);
  Choose(shell, "app_downloads");
  EXPECT_EQ(Calls("new_tab 100 'chrome://downloads'"), 1u);
}

// Without a reader they act on the page as before.
TEST_F(ReaderViewControllerTest, TheMenusPageCommandsWithoutAReader) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_find");
  EXPECT_EQ(Calls("exec 100 37000"), 1u);
}

// --- The keyboard after an overlay closes ------------------------------------

// Mac ReaderPanelController.swift:178-207, :247-260: when the omnibox (or
// another in-window overlay) closes, the focused tab's reader takes the
// keyboard again. The page's focus_content (the address field left by Esc,
// navigate or blur; a press that hands the keyboard back before a menu
// opens) gives it to the presented page and then to the reader's panel, as
// a Space switch does.
TEST_F(ReaderViewControllerTest, FocusContentGivesTheReaderTheKeyboard) {
  const ShellId shell = Start();
  OpenReader();
  host_.focus_log.clear();
  host_.panel_log.clear();
  Page(shell, "{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_EQ(
      host_.panel_log,
      (std::vector<std::string>{"focus:" + std::to_string(shell) + ":900"}));
}

// No reader: the presented page alone, as before.
TEST_F(ReaderViewControllerTest, FocusContentWithoutAReaderIsThePage) {
  const ShellId shell = Start();
  host_.focus_log.clear();
  Page(shell, "{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(host_.panel_log.empty());
}

// The reader hidden because its tab is no longer the focused one: the page.
TEST_F(ReaderViewControllerTest, FocusContentWithAHiddenReaderIsThePage) {
  const ShellId shell = Start();
  OpenReader();
  Change(kBrowser, ActiveTab(2));
  host_.focus_log.clear();
  host_.panel_log.clear();
  Page(shell, "{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(host_.panel_log.empty());
}

// Mac BrowserState.swift:4897-4905 readerOverlayTakesFocus: a reader over
// the pane of the split that is not focused does not take the keyboard.
TEST_F(ReaderViewControllerTest, FocusContentLeavesAnUnfocusedPanesReader) {
  const ShellId shell = Start();
  OpenReader();
  TabsSnapshot split = ActiveTab(2);
  split.items[0].split_id = "sp";
  split.items[1].split_id = "sp";
  TabSplit pair;
  pair.id = "sp";
  pair.tabs = {1, 2};
  split.splits = {pair};
  Change(kBrowser, split);
  host_.focus_log.clear();
  host_.panel_log.clear();
  Page(shell, "{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(host_.panel_log.empty());
}

// The address bar's input panel closed by Escape (the client gives the
// keyboard back from a later task, after the overlay hid): the reader.
TEST_F(ReaderViewControllerTest, TheAddressPanelsEscapeGivesTheReaderKeys) {
  const ShellId shell = Start();
  OpenReader();
  Page(shell,
       "{\"v\":1,\"type\":\"address_panel\",\"text\":\"\",\"x\":10,\"y\":10,"
       "\"width\":200}");
  const std::string open = LastOpen(shell, "input");
  ASSERT_FALSE(open.empty());
  ASSERT_NE(OverlayId(open), 0u);
  host_.focus_log.clear();
  host_.panel_log.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
              std::to_string(OverlayId(open)) + ",\"reason\":\"escape\"}")
                 .c_str());
  host_.RunTasks();
  ASSERT_FALSE(host_.focus_log.empty());
  EXPECT_EQ(host_.focus_log.back(), "instance");
  EXPECT_EQ(
      host_.panel_log,
      (std::vector<std::string>{"focus:" + std::to_string(shell) + ":900"}));
}

// Ctrl+U pressed in the reader views the origin page's source in
// the origin's Browser (a Linux choice: the command acts on the
// origin tab, as the other client commands do), never in the panel Browser.
TEST_F(ReaderViewControllerTest, CtrlUInTheReaderActsOnTheOrigin) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(kVkU, /*ctrl=*/true, false, false));
  EXPECT_EQ(Calls("exec 100 35002"), 1u);
  EXPECT_EQ(Calls("exec 900 35002"), 0u);
}

// Once the user gave View Source a key of its own (Chromium's row,
// accelerator_table.cc), that key views the origin's source from the reader
// and Ctrl+U runs nothing there.
TEST_F(ReaderViewControllerTest, AMovedViewSourceKeyActsOnTheOrigin) {
  host_.chromium_accelerators =
      R"([{"command":35002,"vk":85,"ctrl":true,"shift":false,"alt":false,)"
      R"("reserved":false}])";
  Start();
  OpenReader();
  controller_.SetShortcutOverrides(
      {{35002,
        {ShortcutOverride::Kind::kCustom,
         {kVkU, phi_framework::kShellKeyCtrl | phi_framework::kShellKeyAlt}}}});
  EXPECT_TRUE(PanelPageKey(kVkU, /*ctrl=*/true, false, /*alt=*/true));
  EXPECT_EQ(Calls("exec 100 35002"), 1u);
  EXPECT_EQ(Calls("exec 900 35002"), 0u);
  EXPECT_TRUE(PanelPageKey(kVkU, /*ctrl=*/true, false, false));
  EXPECT_EQ(Calls("exec 100 35002"), 1u);
  EXPECT_EQ(Calls("exec 900 35002"), 0u);
}

// Ctrl+U on a page without a reader stays Chromium's own.
TEST_F(ReaderViewControllerTest, CtrlUOnThePageIsLeftToChromium) {
  Start();
  bool handled = false;
  controller_.OnPageKey(kBrowser, kVkU, /*ctrl=*/true, false, false, &handled);
  host_.RunTasks();
  EXPECT_FALSE(handled);
  EXPECT_TRUE(commands_.calls.empty());
}

// The menu's View Source row with the reader open: the origin's Browser.
TEST_F(ReaderViewControllerTest, TheMenusViewSourceActsOnTheOrigin) {
  const ShellId shell = Start();
  OpenReader();
  OpenAppMenu(shell);
  Choose(shell, "app_view_source");
  EXPECT_EQ(Calls("exec 100 35002"), 1u);
  EXPECT_EQ(Calls("exec 900 35002"), 0u);
}

// The page's own menu row (OnOpenReaderView, a session
// tab id) asks for the tab it names, which need not be the focused one.
TEST_F(ReaderViewControllerTest, ThePagesMenuRowAsksForTheNamedTab) {
  const ShellId shell = Start();
  controller_.OpenReaderViewFromPage(kBrowser, 2);
  host_.RunTasks();
  EXPECT_EQ(broadcasts_,
            (std::vector<std::string>{R"(reader.open {"tabId":2})"}));
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 1u);
}

// Rule 18 (Mac BrowserState+Reader.swift:79-83): a tab the window does not
// hold, or a Browser no Phi window presents, asks nothing.
TEST_F(ReaderViewControllerTest, ThePagesMenuRowIgnoresAnUnknownTab) {
  const ShellId shell = Start();
  controller_.OpenReaderViewFromPage(kBrowser, 99);
  controller_.OpenReaderViewFromPage(12345, 1);
  controller_.OpenReaderViewFromPage(kBrowser, 0);
  host_.RunTasks();
  EXPECT_TRUE(broadcasts_.empty());
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 0u);
}

// Rule 18 never closes: the row on a tab whose reader is open leaves it.
TEST_F(ReaderViewControllerTest, ThePagesMenuRowLeavesAnOpenReader) {
  Start();
  OpenReader();
  host_.panel_log.clear();
  controller_.OpenReaderViewFromPage(kBrowser, 1);
  host_.RunTasks();
  EXPECT_EQ(broadcasts_.size(), 1u);
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(host_.panel_log.empty());
}

// As for the shortcut: in an incognito Phi window the row asks nothing
// and says at once that Reader View is unavailable.
TEST_F(ReaderViewControllerTest,
       ThePagesMenuRowInAnIncognitoWindowSaysUnavailable) {
  Start();
  const ShellId incognito = StartIncognito();
  ASSERT_NE(incognito, 0);
  controller_.OpenReaderViewFromPage(kIncognito, 31);
  host_.RunTasks();
  EXPECT_TRUE(broadcasts_.empty());
  EXPECT_TRUE(SaidUnavailable(incognito));
}

// --- ClientDelegate ---------------------------------------------------------

// Only compared, never dereferenced.
phi_framework::PhiFramework* StandInFramework() {
  static int storage = 0;
  return reinterpret_cast<phi_framework::PhiFramework*>(&storage);
}

class RecordingReaderPort : public ReaderChannelPort {
 public:
  void Respond(const std::string&, const std::string&) override {}
  void Fail(const std::string&, const std::string&) override {}
  bool Broadcast(const std::string& type, const std::string& payload) override {
    broadcasts.push_back(type + " " + payload);
    return true;
  }
  bool PostDelayed(int, std::function<void()>) override { return true; }
  int64_t NowMs() override { return 1; }
  void Log(const std::string&) override {}
  std::vector<std::string> broadcasts;
};

// Reader View's button: the nav
// slice says whether the focused tab is readable (Mac SideAddressBar.swift:
// 608-617 reads Tab.isReaderOfferable of the bar's tab).
class ReaderButtonControllerTest : public ReaderViewControllerTest {
 protected:
  // The "reader" member of the last nav slice `shell`'s page was sent: 1
  // true, 0 false, -1 none sent.
  int LastNavReader(ShellId shell) const {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::string& json = host_.posts[i].json;
      const size_t nav = json.find("\"nav\":{");
      if (host_.posts[i].shell != shell || nav == std::string::npos) {
        continue;
      }
      const size_t end = json.find('}', nav);
      const std::string slice = json.substr(nav, end - nav);
      if (slice.find("\"reader\":true") != std::string::npos) {
        return 1;
      }
      return slice.find("\"reader\":false") != std::string::npos ? 0 : -1;
    }
    return -1;
  }
};

TEST_F(ReaderButtonControllerTest, ChromiumsYesOnTheFocusedTabShowsIt) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  EXPECT_EQ(LastNavReader(shell), 0);
  controller_.OnTabDistillable(kBrowser, 1, true);
  host_.RunTasks();
  EXPECT_EQ(LastNavReader(shell), 1);
}

TEST_F(ReaderButtonControllerTest, OnlyTheFocusedTabsValueIsShown) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  controller_.OnTabDistillable(kBrowser, 2, true);
  host_.RunTasks();
  EXPECT_EQ(LastNavReader(shell), 0);
  Change(kBrowser, ActiveTab(2));
  EXPECT_EQ(LastNavReader(shell), 1);
}

// The debounced judgement through the shell host's delayed task:
// after a navigation to a page without a verdict the value goes off.
TEST_F(ReaderButtonControllerTest, ANavigationJudgesAgainAfterTheWait) {
  const ShellId shell = Start();
  controller_.OnShellPageReady(shell);
  controller_.OnTabDistillable(kBrowser, 1, true);
  host_.RunTasks();
  ASSERT_EQ(LastNavReader(shell), 1);
  controller_.OnTabDistillable(kBrowser, 1, false);
  TabsSnapshot moved = ThreeTabs();
  moved.items[0].url = "https://t1/other";
  ViewOf view(kBrowser, moved);
  host_.tasks.clear();
  controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  EXPECT_EQ(LastNavReader(shell), 1);
  bool waited = false;
  for (const auto& task : host_.tasks) {
    waited = waited || task.delay_ms == 300;
  }
  EXPECT_TRUE(waited);
  host_.RunTasks();
  EXPECT_EQ(LastNavReader(shell), 0);
}

// Mac SideAddressBar.swift:602-606: a click is the toggle of rule 3.
TEST_F(ReaderButtonControllerTest, TheButtonsClickTogglesTheFocusedTab) {
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"reader_toggle\"}");
  EXPECT_EQ(broadcasts_,
            (std::vector<std::string>{R"(reader.open {"tabId":1})"}));
  Arrive();
  Page(shell, "{\"v\":1,\"type\":\"reader_toggle\"}");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
}

// The delegate wires the extension's channel to the controller: Mirage's
// reader.state reaches it (the refusal's notice), the panel's announcement
// carries its origin, and the request goes out through the channel's
// framework call.
TEST(ReaderViewDelegateTest, TheDelegateHandsTheReaderTrafficToTheShell) {
  FakeShellHost host;
  FakeTabBackend tabs;
  FakeOverlayPort overlay;
  tabs.windows[kBrowser] = ThreeTabs();
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&tabs);
  shell.SetOverlayPort(&overlay);
  RecordingReaderPort reader_port;
  ClientDelegate delegate;
  delegate.SetReaderPortForTest(&reader_port);
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  const ShellId id = host.shows.empty() ? 0 : host.shows[0];
  shell.OnOverlayReady(id);
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kBrowser);
  host.RunTasks();
  // Last: the stand-in is never called (only the channel's port is).
  delegate.OnFrameworkReady(StandInFramework(), "");

  bool handled = false;
  delegate.OnUnhandledPageKey(kBrowser, kVkR, true, false, true, &handled);
  host.RunTasks();
  EXPECT_EQ(reader_port.broadcasts,
            (std::vector<std::string>{R"(reader.open {"tabId":1})"}));

  phi_framework::WindowCreation creation;
  creation.window = phi_framework::WindowId{kPanel};
  creation.kind = phi_framework::WindowKind::kReaderPanel;
  creation.opener_window = phi_framework::WindowId{kBrowser};
  creation.opener_tab = phi_framework::TabId{1};
  delegate.OnBrowserWindowCreated(creation);
  TabsSnapshot panel;
  TabItem page;
  page.id = 50;
  page.active = true;
  panel.items = {page};
  ViewOf view(kPanel, panel);
  view.MarkReader(50, 1);
  delegate.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  EXPECT_EQ(
      host.panel_log,
      (std::vector<std::string>{"show:" + std::to_string(id) + ":900:focus"}));

  // The reader is open: Mirage's report ticks the row.
  delegate.OnExtensionMessage("r1", kReaderExtensionId, "reader.state",
                              R"({"tabId":1,"active":true})");
  EXPECT_TRUE(shell.reader_view().ReaderActive(1));
  host.RunTasks();

  // Chromium's verdict and Mirage's reader.offerable reach the shell.
  delegate.OnTabDistillable(kBrowser, 2, true);
  EXPECT_TRUE(shell.reader_offer().Readable(2));
  delegate.OnExtensionMessage("r2", kReaderExtensionId, "reader.offerable",
                              R"({"tabId":3,"offerable":true})");
  EXPECT_TRUE(shell.reader_offer().Readable(3));

  // Rule 18: the framework's OnOpenReaderView (phi_framework_api.h, the
  // page's own menu row) reaches the shell for the tab it names.
  delegate.OnOpenReaderView(kBrowser, 2);
  host.RunTasks();
  EXPECT_EQ(reader_port.broadcasts,
            (std::vector<std::string>{R"(reader.open {"tabId":1})",
                                      R"(reader.open {"tabId":2})"}));
}

// The framework's OnOpenLinkAsSplitFromSurface reaches the shell
// for the reader page (its tab moves into the origin's Browser); a null
// address is nothing. The shell's reader ports are the test's: the
// framework's close would reach no framework here.
TEST(ReaderViewDelegateTest, TheDelegateHandsALinkAsSplitToTheShell) {
  FakeShellHost host;
  FakeTabBackend tabs;
  FakeOverlayPort overlay;
  tabs.windows[kBrowser] = ThreeTabs();
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&tabs);
  shell.SetOverlayPort(&overlay);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  std::vector<int64_t> closed;
  shell.SetReaderPorts(
      [](const std::string&, const std::string&) { return true; },
      [] { return int64_t{1}; },
      [&closed](int64_t window) { closed.push_back(window); });
  delegate.OnProfileLoaded("Default");
  const ShellId id = host.shows.empty() ? 0 : host.shows[0];
  shell.OnOverlayReady(id);
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kBrowser);
  host.RunTasks();
  bool handled = false;
  delegate.OnUnhandledPageKey(kBrowser, kVkR, true, false, true, &handled);
  host.RunTasks();
  shell.OnReaderPanelCreated(kPanel, kBrowser, 1);
  TabsSnapshot panel;
  TabItem page;
  page.id = 50;
  page.active = true;
  panel.items = {page};
  ViewOf view(kPanel, panel);
  view.MarkReader(50, 1);
  delegate.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  ASSERT_EQ(shell.reader_view().ReaderOf(1), kPanel);

  tabs.calls.clear();
  delegate.OnOpenLinkAsSplitFromSurface(kPanel, 50, nullptr);
  EXPECT_TRUE(tabs.calls.empty());
  delegate.OnOpenLinkAsSplitFromSurface(kPanel, 50, "http://127.0.0.1:8/l");
  host.RunTasks();
  ASSERT_FALSE(tabs.calls.empty());
  EXPECT_EQ(tabs.calls[0], "move 900 50 100");
  EXPECT_EQ(closed, (std::vector<int64_t>{kPanel}));
}

// Rule 11 (Mac SpaceSessionController+Actions.swift:341-357 ->
// BrowserState.swift:5210-5219): Back with the keyboard on the origin's
// page (Alt+Left) while the focused tab has its reader open: the reader
// closes, the keyboard goes to the page, nothing navigates; the next press
// goes back.
TEST_F(ReaderViewControllerTest, BackOnTheOriginWithItsReaderClosesIt) {
  Start();
  OpenReader();
  host_.focus_log.clear();
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/true));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(Calls("back 100"), 0u);
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/true));
  EXPECT_EQ(Calls("back 100"), 1u);
}

TEST_F(ReaderViewControllerTest, ForwardOnTheOriginWithItsReaderClosesIt) {
  Start();
  OpenReader();
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/false));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(Calls("forward 100"), 0u);
}

// Mac SidebarHeaderView.swift:944-953: the sidebar's Back and Forward
// buttons (the page's nav_back / nav_forward).
TEST_F(ReaderViewControllerTest, TheSidebarsBackAndForwardCloseTheReader) {
  const ShellId shell = Start();
  OpenReader();
  host_.focus_log.clear();
  Page(shell, R"({"v":1,"type":"nav_back"})");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(TabCalls("back 100"), 0u);
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  Page(shell, R"({"v":1,"type":"nav_back"})");
  EXPECT_EQ(TabCalls("back 100"), 1u);

  closed_.clear();
  PageKey(kBrowser);
  Arrive();
  Page(shell, R"({"v":1,"type":"nav_forward"})");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(TabCalls("forward 100"), 0u);
}

// The "..." menu's Back and Forward rows (Mac: the menu's goBack /
// goForward, SpaceSessionController+Actions.swift:341-357).
TEST_F(ReaderViewControllerTest, TheMenusBackAndForwardCloseTheReader) {
  const ShellId shell = Start();
  OpenReader();
  OpenAppMenu(shell);
  Choose(shell, "app_back");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(Calls("back 100"), 0u);

  closed_.clear();
  PageKey(kBrowser);
  Arrive();
  OpenAppMenu(shell);
  Choose(shell, "app_forward");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(Calls("forward 100"), 0u);
}

// As today: Back on a tab without a reader navigates.
TEST_F(ReaderViewControllerTest, BackWithoutAReaderNavigates) {
  const ShellId shell = Start();
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/true));
  EXPECT_EQ(Calls("back 100"), 1u);
  Page(shell, R"({"v":1,"type":"nav_back"})");
  EXPECT_EQ(TabCalls("back 100"), 1u);
}

// As today: the reader of a tab that is not the focused one (hidden) stays;
// Back navigates the focused tab.
TEST_F(ReaderViewControllerTest, BackOnAnotherTabLeavesAHiddenReader) {
  const ShellId shell = Start();
  OpenReader();
  Change(kBrowser, ActiveTab(2));
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/true));
  Page(shell, R"({"v":1,"type":"nav_back"})");
  EXPECT_TRUE(closed_.empty());
  EXPECT_EQ(Calls("back 100"), 1u);
  EXPECT_EQ(TabCalls("back 100"), 1u);
}

// As today: in a split, Back with the other pane focused navigates that
// pane; the origin pane's reader stays.
TEST_F(ReaderViewControllerTest, BackOnTheOtherPaneLeavesTheReader) {
  const ShellId shell = Start();
  OpenReader();
  TabsSnapshot split = ActiveTab(2);
  split.items[0].split_id = "sp";
  split.items[1].split_id = "sp";
  TabSplit pair;
  pair.id = "sp";
  pair.tabs = {1, 2};
  split.splits = {pair};
  Change(kBrowser, split);
  EXPECT_TRUE(AltArrow(kBrowser, /*back=*/true));
  Page(shell, R"({"v":1,"type":"nav_back"})");
  EXPECT_TRUE(closed_.empty());
  EXPECT_EQ(Calls("back 100"), 1u);
  EXPECT_EQ(TabCalls("back 100"), 1u);
}

// Rule 11 (Mac OmniBoxViewModel.swift:767, BrowserState.swift:5197-5208):
// an address typed into the address bar with the origin's reader open: the
// reader closes and the origin's Browser navigates (its active tab is the
// origin), the panel never.
TEST_F(ReaderViewControllerTest, AnAddressTypedClosesTheReaderFirst) {
  const ShellId shell = Start();
  OpenReader();
  size_t closed_at_navigation = 99;
  tabs_.on_call = [this, &closed_at_navigation](const std::string& call) {
    if (call.rfind("navigate ", 0) == 0) {
      closed_at_navigation = closed_.size();
    }
  };
  SubmitAddress(shell, R"(,"text":"127.0.0.1/next.html")");
  tabs_.on_call = nullptr;
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(closed_at_navigation, 1u);
  EXPECT_EQ(TabCalls("navigate 100 127.0.0.1/next.html"), 1u);
  EXPECT_EQ(TabCalls("navigate 900 127.0.0.1/next.html"), 0u);
}

// The same after Ctrl+L pressed in the reader page (rule 9: the address
// panel opens for the origin).
TEST_F(ReaderViewControllerTest, AnAddressTypedAfterCtrlLInTheReaderCloses) {
  const ShellId shell = Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(0x4C, true, false, false));
  SubmitAddress(shell, R"(,"text":"127.0.0.1/next.html")");
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(TabCalls("navigate 100 127.0.0.1/next.html"), 1u);
}

// Mac's guard: an address typed while the request still waits (no reader
// yet) leaves the request; a hidden reader of another tab stays.
TEST_F(ReaderViewControllerTest, AnAddressTypedWithoutAnOpenReaderKeepsAll) {
  const ShellId shell = Start();
  PageKey(kBrowser);
  SubmitAddress(shell, R"(,"text":"127.0.0.1/next.html")");
  EXPECT_EQ(controller_.overlay().NoticeCount(shell), 1u);
  PageKey(kBrowser);  // Still swallowed.
  EXPECT_EQ(broadcasts_.size(), 1u);
  Arrive();
  Change(kBrowser, ActiveTab(2));
  SubmitAddress(shell, R"(,"text":"127.0.0.1/other.html")");
  EXPECT_TRUE(closed_.empty());
}

// Mac BrowserState.swift:5147-5177: a link followed in the reader
// page: its tab moves into the origin's Browser (MoveTabToWindowById, which
// makes it the active tab), stands right after the origin (a Linux
// choice, in the origin's group), the emptied panel Browser is closed and
// the origin's reader no longer counts (the menu row's tick).
TEST_F(ReaderViewControllerTest, ALinkInTheReaderBecomesATabAfterTheOrigin) {
  const ShellId shell = Start();
  OpenReader();
  controller_.OnReaderState(R"({"tabId":1,"active":true})");
  tabs_.calls.clear();
  PanelFollowsLink("http://127.0.0.1:8000/next.html");
  EXPECT_EQ(TabCalls("move 900 50 100"), 1u);
  EXPECT_EQ(TabCalls("after 100 50 1 "), 1u);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  OpenAppMenu(shell);
  EXPECT_EQ(Row(LastOpen(shell, "menu"), "app_toggle_reader")
                .find("\"checked\":true"),
            std::string::npos);
  // The origin's next toggle asks again.
  PageKey(kBrowser);
  EXPECT_EQ(broadcasts_.size(), 2u);
}

TEST_F(ReaderViewControllerTest, ALinkInTheReaderJoinsTheOriginsGroup) {
  Start();
  TabsSnapshot grouped = ThreeTabs();
  grouped.items[0].group_id = "g";
  tabs_.windows[kBrowser] = grouped;  // What the framework answers.
  Change(kBrowser, grouped);
  OpenReader();
  PanelFollowsLink("http://127.0.0.1:8000/next.html");
  EXPECT_EQ(TabCalls("after 100 50 1 g"), 1u);
}

// A move the framework refused: the tab is not placed; the reader closes
// with the panel Browser.
TEST_F(ReaderViewControllerTest, ARefusedMoveOfTheLinkClosesTheReader) {
  Start();
  OpenReader();
  tabs_.moves_succeed = false;
  PanelFollowsLink("http://127.0.0.1:8000/next.html");
  EXPECT_EQ(TabCalls("move 900 50 100"), 1u);
  for (const std::string& call : tabs_.calls) {
    EXPECT_NE(call.rfind("after ", 0), 0u) << call;
  }
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
}

// ("Open Link in Split View" on a link in the reader page, the
// framework's OnOpenLinkAsSplitFromSurface; Mac BrowserState.swift:
// 4657-4706): the reader page's tab moves into the origin's Browser after
// the origin (as a followed link), a new tab opens the link, stands
// right after it and the two form a split with the new tab the active one
// (the client's OpenAsSplit, Mac openNewTabAsSplit: the partner left, the
// new tab right and focused). The panel Browser is closed, the keyboard
// goes to the page in front, the origin's reader no longer counts.
class ReaderLinkAsSplitTest : public ReaderViewControllerTest {
 protected:
  static constexpr char kLink[] = "http://127.0.0.1:8000/next.html";
  // The framework's strip as the calls change it: the moved tab 50 after
  // the origin, the opened one at the end.
  void FollowTheStrip() {
    tabs_.on_call = [this](const std::string& call) {
      TabsSnapshot& strip = tabs_.windows[kBrowser];
      TabItem item;
      if (call == "move 900 50 100") {
        item.id = 50;
        strip.items.insert(strip.items.begin() + 1, item);
      } else if (call.rfind("open 100 ", 0) == 0 && tabs_.opens_succeed) {
        item.id = tabs_.next_opened;
        strip.items.push_back(item);
      }
    };
  }
  // The calls that change something (snapshot reads left out), in order.
  std::vector<std::string> Changes() const {
    std::vector<std::string> made;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot ", 0) != 0) {
        made.push_back(call);
      }
    }
    return made;
  }
};

TEST_F(ReaderLinkAsSplitTest, TheReaderPageAndTheLinkFormASplit) {
  const ShellId shell = Start();
  OpenReader();
  controller_.OnReaderState(R"({"tabId":1,"active":true})");
  FollowTheStrip();
  tabs_.calls.clear();
  host_.focus_log.clear();
  controller_.OpenLinkAsSplitFromSurface(kPanel, 50, kLink);
  host_.RunTasks();
  EXPECT_EQ(Changes(), (std::vector<std::string>{
                           "move 900 50 100", "after 100 50 1 ",
                           std::string("open 100 ") + kLink,
                           "after 100 9000 50 ", "split 100 9000 50"}));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  OpenAppMenu(shell);
  EXPECT_EQ(Row(LastOpen(shell, "menu"), "app_toggle_reader")
                .find("\"checked\":true"),
            std::string::npos);
  // The origin's next toggle asks again.
  PageKey(kBrowser);
  EXPECT_EQ(broadcasts_.size(), 2u);
}

// A surface that is no Reader panel the client knows: nothing happens, as
// before (Mac :4683-4685).
TEST_F(ReaderLinkAsSplitTest, AnUnknownSurfaceDoesNothing) {
  Start();
  OpenReader();
  tabs_.calls.clear();
  controller_.OpenLinkAsSplitFromSurface(kPanel + 1, 50, kLink);
  controller_.OpenLinkAsSplitFromSurface(kPanel, 51, kLink);
  controller_.OpenLinkAsSplitFromSurface(kBrowser, 1, kLink);
  // An id past int32 whose low bits are the reader page's tab.
  controller_.OpenLinkAsSplitFromSurface(kPanel, (int64_t{1} << 32) + 50,
                                         kLink);
  host_.RunTasks();
  EXPECT_TRUE(tabs_.calls.empty());
  EXPECT_TRUE(closed_.empty());
  EXPECT_EQ(controller_.reader_view().ReaderOf(1), kPanel);
}

// No split: the link's tab could not be opened (Mac :4694-4702: the adopted
// tab is the active one; MoveTabToWindowById made it so).
TEST_F(ReaderLinkAsSplitTest, NoLinkTabLeavesTheAdoptedTabActive) {
  Start();
  OpenReader();
  FollowTheStrip();
  tabs_.opens_succeed = false;
  tabs_.calls.clear();
  controller_.OpenLinkAsSplitFromSurface(kPanel, 50, kLink);
  host_.RunTasks();
  EXPECT_EQ(Changes(),
            (std::vector<std::string>{"move 900 50 100", "after 100 50 1 ",
                                      std::string("open 100 ") + kLink}));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
}

// The link's tab opened but not placed beside the page: no split, the
// link's tab stays a plain tab, the active one (as Mac's timeout leaves its
// new tab, BrowserState+Split.swift:2063-2085, and as OpenAsSplit does).
TEST_F(ReaderLinkAsSplitTest, ARefusedPlacementLeavesTheLinkAPlainTab) {
  Start();
  OpenReader();
  FollowTheStrip();
  tabs_.moves_after_succeed = false;
  tabs_.calls.clear();
  controller_.OpenLinkAsSplitFromSurface(kPanel, 50, kLink);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("open 100 "), 1);
  EXPECT_EQ(tabs_.CountCalls("split "), 0);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
}

// OmniBoxViewModel.swift:657: a suggestion row opened into the current tab
// from the panel Ctrl+L opened in the reader page: the reader closes first,
// the row opens in the origin's Browser.
TEST_F(ReaderViewControllerTest, ASuggestionRowAfterCtrlLInTheReaderCloses) {
  const ShellId shell = Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(0x4C, true, false, false));
  size_t closed_at_open = 99;
  tabs_.on_call = [this, &closed_at_open](const std::string& call) {
    if (call.rfind("omnibox_open ", 0) == 0) {
      closed_at_open = closed_.size();
    }
  };
  Page(shell,
       "{\"v\":1,\"type\":\"address_panel\",\"text\":\"\",\"x\":10,"
       "\"y\":10,\"width\":200}");
  const std::string open = LastOpen(shell, "input");
  ASSERT_FALSE(open.empty());
  ASSERT_NE(OverlayId(open), 0u);
  const std::string id = std::to_string(OverlayId(open));
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"omnibox_query\",\"id\":" + id +
              ",\"text\":\"goo\"}")
                 .c_str());
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"button\",\"id\":" + id +
              ",\"button\":\"submit\",\"text\":\"goo\",\"line\":0}")
                 .c_str());
  host_.RunTasks();
  tabs_.on_call = nullptr;
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPanel}));
  EXPECT_EQ(closed_at_open, 1u);
  EXPECT_EQ(TabCalls("omnibox_open 100 0 current"), 1u);
}

// A tab Chromium opens in the
// panel Browser joins the origin's Browser as a link the origin opened
// (Mac: a new tab of the window, BrowserState.swift:3596-3788): moved
// (MoveTabToWindowById), right after the origin in its group; a background
// one stays in the background (the move made it active: the origin is
// activated again) and the reader is shown again with the keyboard.
class ReaderJoinControllerTest : public ReaderViewControllerTest {
 protected:
  // The framework's strip of Browser 100 as the calls change it: a tab
  // moved in lands at the end, "after" puts it after its anchor.
  void FollowTheStrip() {
    tabs_.on_call = [this](const std::string& call) {
      TabsSnapshot& strip = tabs_.windows[kBrowser];
      int32_t tab = 0;
      int32_t anchor = 0;
      if (std::sscanf(call.c_str(), "move 900 %d 100", &tab) == 1) {
        TabItem item;
        item.id = tab;
        strip.items.push_back(item);
      } else if (std::sscanf(call.c_str(), "after 100 %d %d", &tab, &anchor) ==
                 2) {
        TabItem moved;
        for (auto it = strip.items.begin(); it != strip.items.end(); ++it) {
          if (it->id == tab) {
            moved = *it;
            strip.items.erase(it);
            break;
          }
        }
        for (auto it = strip.items.begin(); it != strip.items.end(); ++it) {
          if (it->id == anchor) {
            strip.items.insert(it + 1, moved);
            break;
          }
        }
      }
    };
  }
  // The panel's snapshot: the reader page (tab 50 of tab 1) and tab `other`
  // showing `url`, the panel's active tab when `active`.
  void PanelGains(int32_t other, const std::string& url, bool active) {
    TabsSnapshot panel;
    TabItem page;
    page.id = 50;
    page.url = "chrome-extension://x/reader.html#tab=1";
    page.active = !active;
    TabItem tab;
    tab.id = other;
    tab.url = url;
    tab.active = active;
    panel.items = {page, tab};
    Change(kPanel, panel, 50, 1);
  }
  std::vector<std::string> Changes() const {
    std::vector<std::string> made;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot ", 0) != 0) {
        made.push_back(call);
      }
    }
    return made;
  }
};

TEST_F(ReaderJoinControllerTest, ABackgroundLinkJoinsTheOriginsBrowser) {
  const ShellId shell = Start();
  OpenReader();
  FollowTheStrip();
  tabs_.calls.clear();
  host_.panel_log.clear();
  PanelGains(60, "http://127.0.0.1:8000/next.html", /*active=*/false);
  EXPECT_EQ(Changes(),
            (std::vector<std::string>{"move 900 60 100", "after 100 60 1 ",
                                      "activate 100 1"}));
  // The reader is shown again with the keyboard (the framework hid it when
  // the move made the new tab the active one; on a shown panel only the
  // focus does anything, shell header rule 57).
  EXPECT_EQ(host_.panel_log,
            (std::vector<std::string>{"show:" + std::to_string(shell) +
                                      ":900:focus"}));
  EXPECT_TRUE(closed_.empty());
}

// Chromium's opener order: the second background link stands after the
// first.
TEST_F(ReaderJoinControllerTest, ASecondBackgroundLinkFollowsTheFirst) {
  Start();
  OpenReader();
  FollowTheStrip();
  PanelGains(60, "http://127.0.0.1:8000/a.html", /*active=*/false);
  tabs_.calls.clear();
  PanelGains(61, "http://127.0.0.1:8000/b.html", /*active=*/false);
  EXPECT_EQ(TabCalls("after 100 61 60 "), 1u);
}

// An active one (any command that opens a foreground tab) stays the active
// tab; the reader hides with its origin (the framework did, rule 57).
TEST_F(ReaderJoinControllerTest, AnActiveTabJoinsAsTheActiveTab) {
  Start();
  OpenReader();
  FollowTheStrip();
  tabs_.calls.clear();
  PanelGains(60, "chrome://history/", /*active=*/true);
  EXPECT_EQ(Changes(),
            (std::vector<std::string>{"move 900 60 100", "after 100 60 1 "}));
}

// In the origin's group, as Chromium puts a link of a grouped opener.
TEST_F(ReaderJoinControllerTest, AJoinedTabIsInTheOriginsGroup) {
  Start();
  TabsSnapshot grouped = ThreeTabs();
  grouped.items[0].group_id = "g";
  tabs_.windows[kBrowser] = grouped;
  Change(kBrowser, grouped);
  OpenReader();
  PanelGains(60, "http://127.0.0.1:8000/next.html", /*active=*/false);
  EXPECT_EQ(TabCalls("after 100 60 1 g"), 1u);
}

// The link's own rules (OnUserOpenedLinkTab, which names the panel
// and the reader page as the opener) run as for a link of the origin: with
// "Group tabs opened from links" on, the tab is grouped with the origin.
TEST_F(ReaderJoinControllerTest, ALinksRulesRunAsForTheOrigin) {
  Start();
  controller_.SetGroupTabsOpenedFromLinks(true);
  OpenReader();
  FollowTheStrip();
  PanelGains(60, "http://127.0.0.1:8000/next.html", /*active=*/false);
  tabs_.calls.clear();
  controller_.OnUserOpenedLinkTab(kPanel, 60, 50, "");
  host_.RunTasks();
  EXPECT_EQ(TabCalls("group_of 100 1,60"), 1u);
}

// Ctrl+H and Ctrl+Shift+Delete pressed in the reader act on the origin's
// Browser, never the panel's (Mac ReaderPanelController.swift:374-405: they
// keep their normal routing). Ctrl+H: Mac selects the window's History tab
// or opens one (CommandDispatcher.swift:174-185).
TEST_F(ReaderJoinControllerTest, CtrlHInTheReaderOpensTheOriginsHistory) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(kVkH, /*ctrl=*/true, false, false));
  EXPECT_EQ(Calls("new_tab 100 'chrome://history'"), 1u);
  EXPECT_EQ(Calls("exec 100 40010"), 0u);
  EXPECT_EQ(Calls("exec 900 40010"), 0u);
}

TEST_F(ReaderJoinControllerTest, CtrlHInTheReaderSelectsTheOriginsHistory) {
  Start();
  OpenReader();
  tabs_.windows[kBrowser].items[1].visible_url = "chrome://history/";
  tabs_.calls.clear();
  EXPECT_TRUE(PanelPageKey(kVkH, /*ctrl=*/true, false, false));
  EXPECT_EQ(TabCalls("activate 100 2"), 1u);
  EXPECT_EQ(Calls("new_tab 100 'chrome://history'"), 0u);
}

TEST_F(ReaderJoinControllerTest, CtrlShiftDeleteInTheReaderActsOnTheOrigin) {
  Start();
  OpenReader();
  EXPECT_TRUE(PanelPageKey(kVkDelete, /*ctrl=*/true, /*shift=*/true, false));
  EXPECT_EQ(Calls("exec 100 40013"), 1u);
  EXPECT_EQ(Calls("exec 900 40013"), 0u);
}

// On a page without a reader Ctrl+Shift+Delete stays Chromium's own.
TEST_F(ReaderJoinControllerTest, CtrlShiftDeleteOnThePageIsLeftToChromium) {
  Start();
  bool handled = false;
  controller_.OnPageKey(kBrowser, kVkDelete, /*ctrl=*/true, /*shift=*/true,
                        false, &handled);
  host_.RunTasks();
  EXPECT_FALSE(handled);
  EXPECT_TRUE(commands_.calls.empty());
}

}  // namespace
}  // namespace phi_client
