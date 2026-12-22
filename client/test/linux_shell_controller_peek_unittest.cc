// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Peek in the shell controller: the announcement, the
// presented instance's tabs and content area, the keys pressed in a Peek,
// Back and Forward, the backdrop page's messages and the delegate's gate.
// Driven through the controller's and the delegate's public interface with
// the fake shell host (its panel and page panel calls, shell header rules
// 57-59) and the fake framework.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/client_delegate.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/peek.h"
#include "client/pinned_tabs.h"
#include "client/shortcut_table.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int32_t kVkEscape = 0x1B;
constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr int32_t kVkR = 0x52;
constexpr int64_t kBrowser = 100;
constexpr int64_t kPeek = 900;
constexpr int64_t kPeek2 = 901;

class PeekControllerTest : public testing::Test {
 protected:
  PeekControllerTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetPeekCloser(
        [this](int64_t window) { closed_.push_back(window); });
    // The framework of version 27: page panels are made and
    // shown, and so are the Peek cards.
    host_.next_page_panel = 7;
    host_.show_page_panel_result = true;
    host_.show_panel_at_result = true;
    host_.page_panel_ready = true;
  }
  void TearDown() override { Run(); }

  // The first window, showing default-space with Browser 100 (tabs 1-3,
  // tab 1 active), its content area at {200, 40, 1000, 700}.
  ShellId Start() {
    tabs_.windows[kBrowser] = ThreeTabs();
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell);
    framework_.ChromiumBrowser(kBrowser);
    Run();
    controller_.OnShellPageMessage(
        shell, R"({"v":1,"type":"content_rect","x":200,"y":40,"width":1000,)"
               R"("height":700})");
    Run();
    host_.panel_log.clear();
    host_.focus_log.clear();
    return shell;
  }
  // Every posted task, also those the tasks post.
  void Run() {
    for (int i = 0; i < 5; ++i) {
      host_.RunTasks();
    }
  }
  // The framework announces a Peek of `tab` of Browser 100 and turns its
  // loop.
  void Announce(int64_t peek, int32_t tab = 1) {
    const size_t calls = host_.panel_log.size();
    const size_t closes = closed_.size();
    controller_.OnPeekCreated(peek, kBrowser, tab, false);
    EXPECT_EQ(host_.panel_log.size(), calls)
        << "nothing inside the announcement";
    EXPECT_EQ(closed_.size(), closes)
        << "nothing closed inside the announcement";
    Run();
  }
  // Browser 100's tab `active` made the active one (a snapshot).
  void Activate(int32_t active, const std::vector<int32_t>& ids = {1, 2, 3}) {
    TabsSnapshot snapshot;
    for (int32_t id : ids) {
      TabItem tab;
      tab.id = id;
      tab.url = "https://t" + std::to_string(id) + "/";
      tab.active = id == active;
      snapshot.items.push_back(tab);
    }
    tabs_.windows[kBrowser] = snapshot;
    ViewOf view(kBrowser, snapshot);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
    Run();
  }
  std::vector<std::string> TakePanels() {
    std::vector<std::string> log;
    log.swap(host_.panel_log);
    return Rewritten(std::move(log));
  }
  // The keyboard calls of host_.focus_log, without the page posts it also
  // lists (the address row's slice follows the shown Peek).
  std::vector<std::string> Focuses() const {
    std::vector<std::string> calls;
    for (const std::string& call : host_.focus_log) {
      if (call != "post") {
        calls.push_back(call);
      }
    }
    return calls;
  }

  FakeShellHost host_;
  LinuxShellController controller_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  FrameworkDriver framework_{&controller_, &host_};
  std::vector<int64_t> closed_;
};

constexpr char kShown[] = "show-at:1:900:240,40,888,700:12:focus";
constexpr char kLayout[] =
    "post-page:1:7:{\"v\":1,\"type\":\"peek_layout\",\"card\":{\"x\":40,\"y\":"
    "0,"
    "\"width\":888,\"height\":700},\"strip\":{\"x\":928,\"y\":0,\"width\":48,"
    "\"height\":700},\"size\":\"large\",\"theme\":\"mint\"}";

// The host sees, from a later task, the backdrop page made and
// shown over the whole content area for the opener tab, then the card with
// the keyboard, then the page told the rectangles.
TEST_F(PeekControllerTest, AnnouncedPeekIsShownOnTheBackdrop) {
  ASSERT_EQ(Start(), 1u);
  Announce(kPeek);
  EXPECT_EQ(TakePanels(),
            Rewritten(std::vector<std::string>{"create-page:1:peek.html",
                                               "show-page:1:7:100:1:1:nofocus",
                                               kShown, kLayout}));
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// A tab switch away and back, and a new content area.
TEST_F(PeekControllerTest, ThePeekFollowsItsOpenerTabAndTheContentArea) {
  const ShellId shell = Start();
  Announce(kPeek);
  TakePanels();
  Activate(2);
  EXPECT_TRUE(TakePanels().empty()) << "the framework hid them";
  Activate(1);
  EXPECT_EQ(TakePanels(), (std::vector<std::string>{
                              "show-page:1:7:100:1:1:nofocus", kShown}));
  controller_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"content_rect","x":0,"y":40,"width":2000,"height":700})");
  Run();
  const std::vector<std::string> log = TakePanels();
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log[0], "show-at:1:900:80,40,1840,700:12:nofocus");
}

// A Peek made while its opener tab is not the active one waits for it.
TEST_F(PeekControllerTest, APeekOfABackgroundTabIsShownWhenItsTabIs) {
  Start();
  Announce(kPeek, 2);
  EXPECT_TRUE(TakePanels().empty());
  Activate(2);
  EXPECT_EQ(TakePanels(),
            Rewritten(std::vector<std::string>{
                "create-page:1:peek.html", "show-page:1:7:100:2:1:nofocus",
                "show-at:1:900:240,40,888,700:12:focus", kLayout}));
}

// A second Peek of the same tab replaces the first.
TEST_F(PeekControllerTest, ASecondPeekOfTheTabReplacesTheFirst) {
  Start();
  Announce(kPeek);
  Announce(kPeek2);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek2));
}

// An unknown opener (no Phi window holds Browser 555) and an off
// the record Peek are closed, from a later task.
TEST_F(PeekControllerTest, APeekOfAnUnknownOrOffTheRecordOpenerIsClosed) {
  Start();
  controller_.OnPeekCreated(kPeek, 555, 1, false);
  controller_.OnPeekCreated(kPeek2, kBrowser, 1, true);
  EXPECT_TRUE(closed_.empty());
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek, kPeek2}));
  EXPECT_TRUE(host_.panel_log.empty());
}

// Escape the Peek's page left closes it; the keyboard goes back
// to the opener's page.
TEST_F(PeekControllerTest, EscapeInThePeekClosesIt) {
  Start();
  Announce(kPeek);
  TakePanels();
  bool handled = false;
  controller_.OnPageKey(kPeek, kVkEscape, false, false, false, &handled);
  EXPECT_TRUE(handled);
  EXPECT_TRUE(closed_.empty()) << "from a later task (header rule 23)";
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_EQ(TakePanels(),
            (std::vector<std::string>{"hide:1:900", "hide-page:1:7"}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
}

// Escape with a modifier, and Escape in the opener's page, close nothing.
TEST_F(PeekControllerTest, OtherEscapesLeaveThePeek) {
  Start();
  Announce(kPeek);
  bool handled = false;
  controller_.OnPageKey(kPeek, kVkEscape, false, true, false, &handled);
  controller_.OnPageKey(kBrowser, kVkEscape, false, false, false, &handled);
  Run();
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// Close Tab pressed with the keyboard in the Peek (a reserved
// chord: OnShellKey with the Peek's id) closes the Peek, never the opener
// tab (Mac PeekPanelController.swift:1325-1328).
TEST_F(PeekControllerTest, CloseTabInThePeekClosesOnlyThePeek) {
  const ShellId shell = Start();
  Announce(kPeek);
  bool handled = false;
  controller_.OnShellKey(shell, kPeek, kVkW, phi_framework::kShellKeyCtrl,
                         &handled);
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  for (const std::string& call : tabs_.calls) {
    EXPECT_NE(call, "close 100 1") << "the opener tab stays";
  }
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
}

// Back and Forward while the Peek is shown close it and do not
// navigate (Mac BrowserState.swift:4628-4639); then they navigate again.
TEST_F(PeekControllerTest, BackAndForwardCloseTheShownPeek) {
  const ShellId shell = Start();
  Announce(kPeek);
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, kVkLeft, phi_framework::kShellKeyAlt,
                         &handled);
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_TRUE(commands_.calls.empty()) << "the navigation is consumed";
  Announce(kPeek2);
  controller_.OnShellKey(shell, kPeek2, kVkRight, phi_framework::kShellKeyAlt,
                         &handled);
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek, kPeek2}));
  EXPECT_TRUE(commands_.calls.empty());
  controller_.OnShellKey(shell, kBrowser, kVkLeft, phi_framework::kShellKeyAlt,
                         &handled);
  Run();
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"back 100"}));
}

// Back on the opener while its Peek is not shown goes back as always.
TEST_F(PeekControllerTest, BackWithAHiddenPeekNavigates) {
  const ShellId shell = Start();
  Announce(kPeek, 2);
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, kVkLeft, phi_framework::kShellKeyAlt,
                         &handled);
  Run();
  EXPECT_TRUE(closed_.empty());
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"back 100"}));
}

// The backdrop's press beside the card closes the Peek.
TEST_F(PeekControllerTest, ThePressBesideTheCardClosesThePeek) {
  Start();
  Announce(kPeek);
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_outside"})");
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
}

// The strip's Close closes the shown Peek as Escape does (Mac
// PeekPanelController.swift:646-648, :713-717).
TEST_F(PeekControllerTest, TheStripsCloseClosesThePeek) {
  Start();
  Announce(kPeek);
  TakePanels();
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_close"})");
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_EQ(TakePanels(),
            (std::vector<std::string>{"hide:1:900", "hide-page:1:7"}));
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
}

// The Peek Browser 900 holding its page, tab 50.
TabsSnapshot PeekTab() {
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 50;
  tab.url = "https://peeked/";
  tab.active = true;
  snapshot.items.push_back(tab);
  return snapshot;
}

// The calls of `calls` that move or place tabs, in order.
std::vector<std::string> Moves(const std::vector<std::string>& calls) {
  std::vector<std::string> moves;
  for (const std::string& call : calls) {
    if (call.starts_with("move ") || call.starts_with("toend ") ||
        call.starts_with("before ") || call.starts_with("place ")) {
      moves.push_back(call);
    }
  }
  return moves;
}

// Open as Tab (Mac BrowserState.swift:4642-4658, adoptPeekTabIntoStrip
// :4502-4563): the Peek's tab moves live into the opener's Browser, to the
// new-tab position (the end while new tabs open at the bottom, Mac
// newTabPositionIndex :5592-5594), the keyboard goes to it, and the emptied
// Peek Browser is closed from a later task; the opener tab is not touched.
TEST_F(PeekControllerTest, OpenAsTabMovesThePeeksTabToTheEnd) {
  Start();
  tabs_.windows[kPeek] = PeekTab();
  Announce(kPeek);
  TakePanels();
  tabs_.calls.clear();
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_open_tab"})");
  EXPECT_EQ(Moves(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "toend 100 50"}));
  EXPECT_EQ(Focuses(), (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(closed_.empty()) << "not inside the message";
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  for (const std::string& call : tabs_.calls) {
    // "<verb> <window> <tab> ...": nothing names tab 1 of Browser 100.
    std::istringstream words(call);
    std::string verb, window, tab;
    words >> verb >> window >> tab;
    EXPECT_FALSE(window == "100" && tab == "1")
        << "the opener tab is left as it was: " << call;
  }
  // The Peek Browser closing afterwards only cleans up.
  controller_.OnBrowserWindowClosing(kPeek);
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
}

// With "Open new tabs: At the top" it goes before the first tab of the
// normal list (Mac :5592-5594, placeAtNewTabPosition :5608-5610).
TEST_F(PeekControllerTest, OpenAsTabAtTheTopGoesBeforeTheFirstNormalTab) {
  Start();
  controller_.SetNewTabsAtTop(true);
  tabs_.windows[kPeek] = PeekTab();
  Announce(kPeek);
  tabs_.calls.clear();
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_open_tab"})");
  EXPECT_EQ(Moves(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "before 100 50 1"}));
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
}

// A refused move leaves the Peek shown and closes nothing.
TEST_F(PeekControllerTest, ARefusedOpenAsTabLeavesThePeek) {
  Start();
  tabs_.windows[kPeek] = PeekTab();
  tabs_.moves_succeed = false;
  Announce(kPeek);
  TakePanels();
  tabs_.calls.clear();
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_open_tab"})");
  Run();
  EXPECT_EQ(Moves(tabs_.calls), (std::vector<std::string>{"move 900 50 100"}));
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(TakePanels().empty());
  EXPECT_TRUE(Focuses().empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// A Peek Browser with no tab to move (its page gone): nothing is moved.
TEST_F(PeekControllerTest, OpenAsTabOfAnEmptyPeekMovesNothing) {
  Start();
  tabs_.windows[kPeek] = TabsSnapshot();
  Announce(kPeek);
  tabs_.calls.clear();
  controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_open_tab"})");
  Run();
  EXPECT_TRUE(Moves(tabs_.calls).empty());
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// A Space switch and back with the card shown (Mac PeekPanelController.
// swift:492-500, :588-594, :721-740: the card comes back with the
// keyboard): the switch gives the presented page the keyboard first,
// then the shown Peek takes it.
TEST_F(PeekControllerTest, ASpaceSwitchBackGivesTheCardTheKeyboard) {
  source_.spaces.push_back(StyledSpace("s2"));
  const ShellId shell = Start();
  Announce(kPeek);
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  Run();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  Run();
  ASSERT_EQ(host_.presented_now[shell], 200);
  TakePanels();
  host_.focus_log.clear();
  controller_.OnShellKey(shell, 200, 0x31, kCtrl, &handled);  // Ctrl+1.
  Run();
  ASSERT_EQ(host_.presented_now[shell], kBrowser);
  const std::vector<std::string> panels = TakePanels();
  ASSERT_FALSE(panels.empty());
  EXPECT_EQ(panels.back(), "focus:1:900") << ::testing::PrintToString(panels);
  EXPECT_EQ(
      std::count(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      1);
}

// A tab switch and back gives the card the keyboard by its own show (no
// FocusPresentedInstance after it).
TEST_F(PeekControllerTest, ATabSwitchBackShowsTheCardWithTheKeyboard) {
  Start();
  Announce(kPeek);
  Activate(2);
  TakePanels();
  host_.focus_log.clear();
  Activate(1);
  EXPECT_EQ(TakePanels(), (std::vector<std::string>{
                              "show-page:1:7:100:1:1:nofocus", kShown}));
  EXPECT_EQ(
      std::count(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      0);
}

constexpr int64_t kReader = 800;

// Ctrl+Alt+R asked for tab 1's Reader and its page (tab 60) arrived in the
// panel Browser 800 (as linux_shell_controller_reader_view_unittest.cc).
void OpenReaderOf(LinuxShellController& controller, FakeShellHost& host) {
  controller.SetReaderPorts([](const std::string& /*type*/,
                               const std::string& /*payload*/) { return true; },
                            [] { return int64_t{0}; },
                            [](int64_t /*window*/) {});
  bool handled = false;
  controller.OnPageKey(kBrowser, kVkR, /*ctrl=*/true, /*shift=*/false,
                       /*alt=*/true, &handled);
  host.RunTasks();
  controller.OnReaderPanelCreated(kReader, kBrowser, 1);
  TabsSnapshot panel;
  TabItem tab;
  tab.id = 60;
  tab.url = "chrome-extension://x/reader.html#tab=1";
  tab.active = true;
  panel.items = {tab};
  ViewOf view(kReader, panel);
  view.MarkReader(60, 1);
  controller.OnWindowChanged(view.view, WindowChangeReason::kTabs);
}

// A Peek whose opener is a Reader panel (shell header rule 59, version 28:
// the framework names the panel and its tab; Mac BrowserState.swift:
// 4229-4235, :5173-5175: such a link opens as a new foreground tab): no
// card, nothing inside the announcement; from a later task its address
// opens as a new tab of the Reader's origin Browser (at the new-tab
// position, Chromium's foreground new tab), the Peek Browser closes and the
// keyboard goes to the presented instance. The origin tab's own Peek stays
// shown.
TEST_F(PeekControllerTest, APeekFromAReaderPageOpensAsANewTab) {
  Start();
  // The Reader first: Ctrl+Alt+R does nothing while a Peek is shown.
  OpenReaderOf(controller_, host_);
  Run();
  Announce(kPeek2);
  TakePanels();
  host_.focus_log.clear();
  tabs_.windows[kPeek] = PeekTab();
  tabs_.calls.clear();
  commands_.calls.clear();
  const size_t calls = host_.panel_log.size();
  controller_.OnPeekCreated(kPeek, kReader, 60, false);
  EXPECT_EQ(host_.panel_log.size(), calls) << "nothing inside";
  EXPECT_TRUE(commands_.calls.empty()) << "nothing inside";
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
  Run();
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"new_tab 100 'https://peeked/'"}));
  EXPECT_TRUE(Moves(tabs_.calls).empty()) << "the Peek's tab is not moved";
  EXPECT_EQ(
      std::count(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      1);
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  for (const std::string& call : TakePanels()) {
    EXPECT_FALSE(call.starts_with("show-at:1:900") ||
                 call.starts_with("hide:1:901"))
        << call;
  }
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek2));
}

// Inside the later task the Peek's page has committed nothing yet: the
// address it is loading opens (TabItem::visible_url).
TEST_F(PeekControllerTest, APeekFromAReaderStillLoadingOpensItsAddress) {
  Start();
  OpenReaderOf(controller_, host_);
  Run();
  TabsSnapshot loading = PeekTab();
  loading.items[0].url.clear();
  loading.items[0].visible_url = "https://loading/";
  tabs_.windows[kPeek] = loading;
  commands_.calls.clear();
  controller_.OnPeekCreated(kPeek, kReader, 60, false);
  Run();
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"new_tab 100 'https://loading/'"}));
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
}

// The Peek Browser holds no tab yet: it is closed, nothing opened or shown.
TEST_F(PeekControllerTest, ANewTabFromAReaderWithoutAnAddressClosesThePeek) {
  Start();
  OpenReaderOf(controller_, host_);
  Run();
  TakePanels();
  tabs_.windows[kPeek] = TabsSnapshot();
  controller_.OnPeekCreated(kPeek, kReader, 60, false);
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(TakePanels().empty());
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
}

// A Reader panel whose page has not arrived: the Peek is closed from a
// later task, nothing moved (Linux's choice, as a Peek of an unknown
// opener: no origin is known to open it in).
TEST_F(PeekControllerTest, APeekFromAReaderWithoutItsPageIsClosed) {
  Start();
  controller_.SetReaderPorts(
      [](const std::string& /*type*/, const std::string& /*payload*/) {
        return true;
      },
      [] { return int64_t{0}; }, [](int64_t /*window*/) {});
  bool handled = false;
  controller_.OnPageKey(kBrowser, kVkR, /*ctrl=*/true, /*shift=*/false,
                        /*alt=*/true, &handled);
  Run();
  controller_.OnReaderPanelCreated(kReader, kBrowser, 1);
  Run();
  tabs_.windows[kPeek] = PeekTab();
  tabs_.calls.clear();
  controller_.OnPeekCreated(kPeek, kReader, 60, false);
  EXPECT_TRUE(closed_.empty());
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_TRUE(Moves(tabs_.calls).empty());
}

// One tab of Browser 100's strip.
struct Row {
  Row(int32_t id,
      std::string url,
      std::string tag = "",
      std::string split = "",
      std::string group = "")
      : id(id),
        url(std::move(url)),
        tag(std::move(tag)),
        split(std::move(split)),
        group(std::move(group)) {}
  int32_t id;
  std::string url;
  std::string tag;
  std::string split;
  std::string group;
};

// Browser 100's strip set to `rows` (tab `active` the active one) and
// `splits`, and told to the controller.
void SetStrip(LinuxShellController& controller,
              FakeTabBackend& tabs,
              int32_t active,
              const std::vector<Row>& rows,
              const std::vector<TabSplit>& splits = {}) {
  TabsSnapshot snapshot;
  for (const Row& row : rows) {
    TabItem tab;
    tab.id = row.id;
    tab.url = row.url;
    tab.tag = row.tag;
    tab.split_id = row.split;
    tab.group_id = row.group;
    tab.active = row.id == active;
    snapshot.items.push_back(tab);
  }
  snapshot.splits = splits;
  tabs.windows[kBrowser] = snapshot;
  ViewOf view(kBrowser, snapshot);
  controller.OnWindowChanged(view.view, WindowChangeReason::kTabs);
}

// The calls of `calls` that move, open, place, split, mark or activate tabs,
// in order.
std::vector<std::string> Arranges(const std::vector<std::string>& calls) {
  std::vector<std::string> out;
  for (const std::string& call : calls) {
    for (const char* verb :
         {"move ", "toend ", "before ", "place ", "after ", "open ", "split ",
          "tag ", "keep ", "unkeep ", "activate ", "close "}) {
      if (call.starts_with(verb)) {
        out.push_back(call);
        break;
      }
    }
  }
  return out;
}

class PeekSplitTest : public PeekControllerTest {
 protected:
  // A Peek of tab 1 of Browser 100, shown, whose page is tab 50; the strip
  // `rows` with tab 1 active.
  void Open(const std::vector<Row>& rows,
            const std::vector<TabSplit>& splits = {}) {
    Start();
    SetStrip(controller_, tabs_, 1, rows, splits);
    Run();
    tabs_.windows[kPeek] = PeekTab();
    Announce(kPeek);
    ASSERT_TRUE(controller_.peek().IsPeek(kPeek));
    TakePanels();
    host_.focus_log.clear();
    tabs_.calls.clear();
  }
  void PressSplit() {
    controller_.OnPagePanelMessage(1, 7, R"({"v":1,"type":"peek_open_split"})");
  }
  // The Peek is gone, its backdrop hidden, the keyboard given to the
  // presented instance, and its emptied Browser closed from a later task.
  void ExpectDone() {
    EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
    EXPECT_EQ(TakePanels(), (std::vector<std::string>{"hide-page:1:7"}));
    EXPECT_EQ(Focuses(), (std::vector<std::string>{"instance"}));
    EXPECT_TRUE(closed_.empty()) << "not inside the message";
    Run();
    EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  }
};

const std::vector<Row> kPlain = {{1, "https://t1/", "", "", "g1"},
                                 {2, "https://t2/", "", "", "g1"},
                                 {3, "https://t3/"}};

// Open as Split View with a plain opener (Mac BrowserState.swift:4690-4700):
// the Peek's page moves into the opener's Browser, right after the opener in
// its group (as the Reader's adoption), and the two make a side-by-side split
// with the opener primary: the framework orders the panes by strip position,
// so the opener is the left pane (Mac createSplit(leftTabId: opener,
// rightTabId: peek), slot 0, BrowserState+Split.swift:853-861) and stays
// the focused one (the anchor, :841-845).
TEST_F(PeekSplitTest, APlainOpenerAndThePeeksPageMakeASplit) {
  Open(kPlain);
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "after 100 50 1 g1",
                                      "split 100 1 50"}));
  ExpectDone();
}

// An opener that is a pane of a split (Mac :4673-4689, :4703-4750): its split
// stays as it is; the Peek's page goes right after that split (Mac's link
// placement, NativeTabDecisionEngine.swift:606-621), a new tab opens on the
// opener's address and is placed right before the Peek's page (Mac
// openNewTabAsSplit with newTabSlot .left, BrowserState+Split.swift:
// 2228-2241), and the two make a split with the new tab primary: left and
// focused.
TEST_F(PeekSplitTest, AnOpenerInASplitIsPairedAsACopy) {
  Open({{1, "https://t1/", "", "s9"},
        {2, "https://t2/", "", "s9"},
        {3, "https://t3/"}},
       {TabSplit{.id = "s9", .horizontal = false, .tabs = {1, 2}}});
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{
                "move 900 50 100", "after 100 50 2 ", "open 100 https://t1/",
                "after 100 9000 2 ", "split 100 9000 50"}));
  ExpectDone();
}

// The same with the split's panes the other way round in the strip: the
// Peek's page follows the split's last pane, whichever is the opener.
TEST_F(PeekSplitTest, ThePeeksPageFollowsTheWholeSplit) {
  Open({{3, "https://t3/"},
        {2, "https://t2/", "", "s9", "g1"},
        {1, "https://t1/", "", "s9", "g1"}},
       {TabSplit{.id = "s9", .horizontal = false, .tabs = {2, 1}}});
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{
                "move 900 50 100", "after 100 50 1 g1", "open 100 https://t1/",
                "after 100 9000 1 g1", "split 100 9000 50"}));
  ExpectDone();
}

// A pane opener with no address: Open as Tab (Mac :4678-4687).
TEST_F(PeekSplitTest, AnOpenerInASplitWithNoAddressOpensAsTab) {
  Open({{1, "", "", "s9"}, {2, "https://t2/", "", "s9"}, {3, "https://t3/"}},
       {TabSplit{.id = "s9", .horizontal = false, .tabs = {1, 2}}});
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "toend 100 50"}));
  ExpectDone();
}

// No split made (Mac :4741-4748): the Peek's page stays a plain tab and is
// the focused one.
TEST_F(PeekSplitTest, ARefusedSplitLeavesThePeeksPageFocused) {
  Open(kPlain);
  tabs_.splits_succeed = false;
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "after 100 50 1 g1",
                                      "split 100 1 50", "activate 100 50"}));
  ExpectDone();
}

// The opener's copy not opened (Mac openNewTabAsSplit false): the same.
TEST_F(PeekSplitTest, NoCopyOfASplitOpenerLeavesThePeeksPageFocused) {
  Open({{1, "https://t1/", "", "s9"},
        {2, "https://t2/", "", "s9"},
        {3, "https://t3/"}},
       {TabSplit{.id = "s9", .horizontal = false, .tabs = {1, 2}}});
  tabs_.opens_succeed = false;
  PressSplit();
  EXPECT_EQ(
      Arranges(tabs_.calls),
      (std::vector<std::string>{"move 900 50 100", "after 100 50 2 ",
                                "open 100 https://t1/", "activate 100 50"}));
  ExpectDone();
}

// The copy opened but no split made: the copy stays open on its own (as
// Mac's timeout leaves its tab, BrowserState+Split.swift:2063-2085) and the
// Peek's page is the focused plain tab.
TEST_F(PeekSplitTest, ARefusedSplitWithACopyLeavesBothTabs) {
  Open({{1, "https://t1/", "", "s9"},
        {2, "https://t2/", "", "s9"},
        {3, "https://t3/"}},
       {TabSplit{.id = "s9", .horizontal = false, .tabs = {1, 2}}});
  tabs_.splits_succeed = false;
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{
                "move 900 50 100", "after 100 50 2 ", "open 100 https://t1/",
                "after 100 9000 2 ", "split 100 9000 50", "activate 100 50"}));
  ExpectDone();
}

// A bookmark's tab as the opener (Mac makeTabNormalOpened, BrowserState+
// Split.swift:1669-1677): its mark is cleared before the split, so the
// bookmark no longer reads open and the split is a plain one.
TEST_F(PeekSplitTest, ABookmarksOpenerLosesItsMarkBeforeTheSplit) {
  BookmarkNode mark;
  mark.guid = "bm";
  mark.title = "t1";
  mark.url = "https://t1/";
  source_.bookmarks.Tree("default-space") = {mark};
  Open({{1, "https://t1/", "bm"}, {2, "https://t2/"}, {3, "https://t3/"}});
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "after 100 50 1 ",
                                      "tag 100 1 ", "split 100 1 50"}));
  ExpectDone();
}

// A pinned record's tab as the opener (Mac makeTabNormalOpened ->
// demotePinnedTabLeavingPlaceholder, BrowserState+Split.swift:1603-1668;
// the tab is released from its record
// (mark and keep-loaded cleared, as PinnedActions::Release) before the split;
// the record stays where it was, a closed cell.
TEST_F(PeekSplitTest, APinnedOpenerIsReleasedAndItsRecordStays) {
  PinRecord pin;
  pin.guid = "P1";
  pin.url = "https://t1/";
  pin.title = "t1";
  PinRecord other;
  other.guid = "P2";
  other.url = "https://p2/";
  source_.pins.records = {other, pin};
  Open({{1, "https://t1/", "P1"}, {2, "https://t2/"}, {3, "https://t3/"}});
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "after 100 50 1 ",
                                      "tag 100 1 ", "unkeep 100 1",
                                      "split 100 1 50"}));
  ASSERT_EQ(source_.pins.records.size(), 2u);
  EXPECT_EQ(source_.pins.records[1].guid, "P1") << "in its slot";
  for (const std::string& call : source_.pins.calls) {
    EXPECT_FALSE(call.starts_with("remove ") || call.starts_with("create "))
        << call;
  }
  ExpectDone();
}

// The opener tab gone (Mac :4669-4672): Open as Tab. On Linux the opener's
// loss closes the Peek first; this is the guard for a strip that has
// changed without the client having heard of it yet.
TEST_F(PeekSplitTest, AnOpenerGoneOpensAsTab) {
  Open(kPlain);
  tabs_.windows[kBrowser].items.erase(tabs_.windows[kBrowser].items.begin());
  PressSplit();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "toend 100 50"}));
  ExpectDone();
}

// A refused move: the Peek stays shown and nothing is closed.
TEST_F(PeekSplitTest, ARefusedMoveLeavesThePeek) {
  Open(kPlain);
  tabs_.moves_succeed = false;
  PressSplit();
  Run();
  EXPECT_EQ(Arranges(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100"}));
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(TakePanels().empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// The backdrop page is told the layout when it says it is ready.
TEST_F(PeekControllerTest, TheBackdropIsToldWhenReady) {
  host_.page_panel_ready = false;
  Start();
  Announce(kPeek);
  TakePanels();
  host_.page_panel_ready = true;
  controller_.OnPagePanelReady(1, 7);
  EXPECT_EQ(TakePanels(), Rewritten(std::vector<std::string>{kLayout}));
}

// The opener tab closed (gone from the snapshot) closes the Peek.
TEST_F(PeekControllerTest, TheOpenerTabClosedClosesThePeek) {
  Start();
  Announce(kPeek);
  Activate(2, {2, 3});
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
}

// The opener window closing closes its Peek from a later task
// (shared ABI rule 4); the Peek's own closing only cleans up.
TEST_F(PeekControllerTest, TheOpenerWindowClosingClosesThePeekLater) {
  Start();
  Announce(kPeek);
  controller_.OnBrowserWindowClosing(kBrowser);
  EXPECT_TRUE(closed_.empty());
  Run();
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
}

TEST_F(PeekControllerTest, ThePeekClosingByItselfOnlyCleansUp) {
  Start();
  Announce(kPeek);
  TakePanels();
  controller_.OnBrowserWindowClosing(kPeek);
  Run();
  EXPECT_TRUE(closed_.empty());
  EXPECT_EQ(TakePanels(), (std::vector<std::string>{"hide-page:1:7"}));
  EXPECT_TRUE(host_.focus_log.empty());
  EXPECT_FALSE(controller_.peek().IsPeek(kPeek));
}

// Turning Peek off: the Peek of a tab in a Space the window does not show
// becomes a tab of its Space's Browser, and the window stays where it is: the
// framework's move calls Show on that Browser, which is not the page asking
// for the user (Mac expandPeekIntoTab only changes that Space's active tab,
// BrowserState.swift:4642-4658).
TEST_F(PeekControllerTest, TurningPeekOffSwitchesAndRaisesNothing) {
  source_.spaces = {StyledSpace("default-space"), StyledSpace("s2")};
  const ShellId shell = Start();
  tabs_.windows[kPeek] = PeekTab();
  Announce(kPeek);
  bool handled = false;
  controller_.OnPageKey(kBrowser, '2', /*ctrl=*/true, /*shift=*/false,
                        /*alt=*/false, &handled);
  Run();
  framework_.RequestedBrowser(200, 1);
  Run();
  ASSERT_EQ(host_.presents.back().window, 200);
  const size_t presents = host_.presents.size();
  host_.shows.clear();
  tabs_.calls.clear();
  bool claimed = false;
  tabs_.on_move = [this, &claimed] {
    controller_.OnHostedWindowShow(kBrowser, /*activate=*/true, &claimed);
  };
  controller_.SetPeekSettings(false, PeekSize::kLarge);
  Run();
  EXPECT_EQ(Moves(tabs_.calls),
            (std::vector<std::string>{"move 900 50 100", "toend 100 50"}));
  EXPECT_TRUE(claimed);
  EXPECT_EQ(host_.presents.size(), presents) << "no Space switch";
  EXPECT_TRUE(host_.shows.empty()) << "no window raised";
  EXPECT_EQ(closed_, (std::vector<int64_t>{kPeek}));
  // After the move, the page asking for attention switches as always.
  controller_.OnHostedWindowShow(kBrowser, /*activate=*/true, &claimed);
  EXPECT_EQ(host_.presents.back().window, kBrowser);
  EXPECT_EQ(host_.shows, (std::vector<ShellId>{shell}));
}

// The size reaches the shown card.
TEST_F(PeekControllerTest, ThePeekSettingsSizePlacesTheShownCard) {
  Start();
  Announce(kPeek);
  TakePanels();
  controller_.SetPeekSettings(true, PeekSize::kMedium);
  const std::vector<std::string> log = TakePanels();
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log[0], "show-at:1:900:300,40,800,700:12:nofocus");
}

// The strip of the layout the backdrop page was told last, as the message
// has it.
std::string LastStrip(const std::vector<std::string>& log) {
  std::string strip;
  for (const std::string& line : log) {
    const size_t at = line.find('{');
    if (at == std::string::npos) {
      continue;
    }
    const std::string told = Member(line.substr(at), "strip");
    if (told.starts_with('{')) {
      strip = told;
    }
  }
  return strip;
}

constexpr char kStripAtTop[] = R"({"x":928,"y":0,"width":48,"height":700})";
constexpr char kStripBelowIsland[] =
    R"({"x":928,"y":36,"width":48,"height":664})";

// The window has the corner island with the page-drawn frame, a window button
// on the right and no fullscreen (shell header rule 36): the Peek's strip
// then starts below it, and follows each change.
TEST_F(PeekControllerTest, ThePeeksStripClearsTheCornerIslandWhileThereIsOne) {
  const ShellId shell = Start();
  controller_.OnShellFrame(shell, 0, ":minimize,maximize,close");
  Run();
  Announce(kPeek);
  EXPECT_TRUE(JsonEq(kStripBelowIsland, LastStrip(TakePanels())));

  const struct {
    uint32_t state;
    const char* layout;
  } without[] = {
      {phi_framework::kShellFrameFullscreen, ":minimize,maximize,close"},
      {phi_framework::kShellFrameContentFullscreen, ":close"},
      {phi_framework::kShellFrameSystem, ":minimize,maximize,close"},
      {0, "close,minimize,maximize:"},
  };
  for (const auto& frame : without) {
    SCOPED_TRACE(std::to_string(frame.state) + " " + frame.layout);
    controller_.OnShellFrame(shell, frame.state, frame.layout);
    Run();
    EXPECT_TRUE(JsonEq(kStripAtTop, LastStrip(TakePanels())));
    // Maximized and tiled windows have the island too.
    controller_.OnShellFrame(
        shell,
        phi_framework::kShellFrameMaximized | phi_framework::kShellFrameTiled,
        ":close");
    Run();
    EXPECT_TRUE(JsonEq(kStripBelowIsland, LastStrip(TakePanels())));
  }
}

// Under Balanced the island is off (the page draws the buttons in the web
// header), so a shown Peek's strip starts at the top, and below the island
// again under Performance.
TEST_F(PeekControllerTest,
       TheStripStartsAtTheTopUnderBalancedAndBelowUnderPerformance) {
  const ShellId shell = Start();
  controller_.OnShellFrame(shell, 0, ":minimize,maximize,close");
  Run();
  Announce(kPeek);
  EXPECT_TRUE(JsonEq(kStripBelowIsland, LastStrip(TakePanels())));
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  Run();
  EXPECT_TRUE(JsonEq(kStripAtTop, LastStrip(TakePanels())));
  // A frame report under Balanced keeps it there: no new strip is sent.
  controller_.OnShellFrame(shell, phi_framework::kShellFrameMaximized,
                           ":minimize,maximize,close");
  Run();
  EXPECT_TRUE(LastStrip(TakePanels()).empty());
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  Run();
  EXPECT_TRUE(JsonEq(kStripBelowIsland, LastStrip(TakePanels())));
}

// With the switch off, a kPeek the framework had already made still reaches
// the module through the delegate and becomes a tab.
TEST(PeekDelegateTest, APeekMadeWhilePeekIsOffBecomesATab) {
  FakeShellHost host;
  FakeTabBackend tabs;
  FakeOverlayPort overlay;
  tabs.windows[kBrowser] = ThreeTabs();
  tabs.windows[kPeek] = PeekTab();
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&tabs);
  shell.SetOverlayPort(&overlay);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  const ShellId id = host.shows.empty() ? 0 : host.shows[0];
  shell.OnOverlayReady(id);
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kBrowser);
  host.RunTasks();
  shell.SetPeekSettings(false, PeekSize::kLarge);
  tabs.calls.clear();
  host.panel_log.clear();

  phi_framework::WindowCreation creation;
  creation.window = phi_framework::WindowId{kPeek};
  creation.kind = phi_framework::WindowKind::kPeek;
  creation.opener_window = phi_framework::WindowId{kBrowser};
  creation.opener_tab = phi_framework::TabId{1};
  creation.peek_explicit = true;
  delegate.OnBrowserWindowCreated(creation);
  EXPECT_TRUE(Moves(tabs.calls).empty()) << "not inside the announcement";
  for (int i = 0; i < 3; ++i) {
    host.RunTasks();
  }
  EXPECT_EQ(Moves(tabs.calls),
            (std::vector<std::string>{"move 900 50 100", "toend 100 50"}));
  EXPECT_TRUE(host.panel_log.empty()) << "never shown";
}

// The product turns explicit Peek on (client_delegate.cc,
// SetPeekPreferences(true, true); Mac PhiPreferences.swift:243-246): a kPeek
// announcement through the delegate enters the module and its card is shown
// from a later task over the opener tab (shell header rule 59).
TEST(PeekDelegateTest, APeekThroughTheDelegateIsShown) {
  FakeShellHost host;
  host.next_page_panel = 7;
  host.show_page_panel_result = true;
  host.show_panel_at_result = true;
  FakeTabBackend tabs;
  FakeOverlayPort overlay;
  tabs.windows[kBrowser] = ThreeTabs();
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&tabs);
  shell.SetOverlayPort(&overlay);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  const ShellId id = host.shows.empty() ? 0 : host.shows[0];
  shell.OnOverlayReady(id);
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(kBrowser);
  host.RunTasks();
  shell.OnShellPageMessage(
      id, R"({"v":1,"type":"content_rect","x":200,"y":40,"width":1000,)"
          R"("height":700})");
  host.RunTasks();
  host.panel_log.clear();

  phi_framework::WindowCreation creation;
  creation.window = phi_framework::WindowId{kPeek};
  creation.kind = phi_framework::WindowKind::kPeek;
  creation.opener_window = phi_framework::WindowId{kBrowser};
  creation.opener_tab = phi_framework::TabId{1};
  creation.peek_explicit = true;
  delegate.OnBrowserWindowCreated(creation);
  for (int i = 0; i < 3; ++i) {
    host.RunTasks();
  }
  EXPECT_TRUE(shell.peek().IsPeek(kPeek));
  // The Large card over the content area {200, 40, 1000, 700} (kShown).
  EXPECT_EQ(std::count(host.panel_log.begin(), host.panel_log.end(),
                       std::string(kShown)),
            1);
}

// --- Page commands on the shown Peek ---------------------------------------

// Mac pageCommandTarget (BrowserState.swift:4851-4870): the page commands act
// on the Peek in front of the focused tab, else on the tab.
class PeekPageCommandTest : public PeekControllerTest {
 protected:
  // A shown Peek 900 of tab 1, its page https://peeked/ "Peeked".
  ShellId Shown() {
    const ShellId shell = Start();
    tabs_.windows[kPeek] = PeekTab();
    tabs_.windows[kPeek].items[0].title = "Peeked";
    Announce(kPeek);
    commands_.calls.clear();
    tabs_.calls.clear();
    return shell;
  }
  // A key the Peek's page left (OnUnhandledPageKey with its id); not run.
  void CardKey(int32_t vk, uint32_t modifiers, int64_t from = kPeek) {
    bool handled = false;
    controller_.OnPageKey(from, vk, (modifiers & kCtrl) != 0,
                          (modifiers & phi_framework::kShellKeyShift) != 0,
                          (modifiers & phi_framework::kShellKeyAlt) != 0,
                          &handled);
    EXPECT_TRUE(handled);
  }
  // A reserved chord with the keyboard in the Peek (OnShellKey with its
  // id), or in the sidebar (`from` the presented instance); not run.
  void ShellKey(ShellId shell,
                int32_t vk,
                uint32_t modifiers,
                int64_t from = kPeek) {
    bool handled = false;
    controller_.OnShellKey(shell, from, vk, modifiers, &handled);
    EXPECT_TRUE(handled);
  }
  std::string LastOpen(ShellId shell) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find("\"kind\":\"menu\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  void OpenAppMenu(ShellId shell) {
    controller_.OnShellPageMessage(
        shell, R"({"v":1,"type":"app_menu","x":250,"y":32,"width":24,)"
               R"("height":24})");
    Run();
  }
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell);
    ASSERT_FALSE(open.empty());
    ASSERT_NE(OverlayId(open), 0u);
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(OverlayId(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    Run();
  }
  // The JSON of row `id` in the last menu opened on `shell`.
  std::string MenuRow(ShellId shell, const std::string& id) {
    return OverlayMenuRow(LastOpen(shell), id);
  }
};

constexpr int32_t kVkF12 = 0x7B;
constexpr int32_t kVkD = 0x44;
constexpr uint32_t kShift = phi_framework::kShellKeyShift;
constexpr uint32_t kAlt = phi_framework::kShellKeyAlt;

// Reload and the developer tools pressed in the card act on the
// Peek's Browser (Mac SpaceSessionController+Actions.swift:336-338,
// BrowserState.swift:4858-4860), from a later task, never on the opener.
TEST_F(PeekPageCommandTest, ReloadAndDevToolsInTheCardActOnThePeek) {
  const ShellId shell = Shown();
  CardKey(kVkR, kCtrl);
  ShellKey(shell, kVkF12, 0);
  ShellKey(shell, 0x49, kCtrl | kShift);  // Ctrl+Shift+I.
  EXPECT_TRUE(commands_.calls.empty()) << "from a later task";
  Run();
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"reload 900", "exec 900 40237",
                                      "exec 900 40004"}));
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// Every other command is the opener's Phi window's, as before.
TEST_F(PeekPageCommandTest, OtherKeysInTheCardActOnTheOpener) {
  const ShellId shell = Shown();
  ShellKey(shell, 0x54, kCtrl);  // Ctrl+T.
  Run();
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"new_tab 100 ''"}));
}

// The Peek closes while its keys are posted: nothing runs, neither
// on the dead id nor on the opener.
TEST_F(PeekPageCommandTest, AKeyOfAPeekThatClosedMeanwhileIsDropped) {
  const ShellId shell = Shown();
  CardKey(kVkR, kCtrl);
  ShellKey(shell, kVkF12, 0);
  ShellKey(shell, 0x54, kCtrl);  // Ctrl+T, a window command.
  controller_.OnBrowserWindowClosing(kPeek);
  Run();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(tabs_.calls.empty());
}

// The opener's Browser closes with a posted key of its Peek.
TEST_F(PeekPageCommandTest, AKeyWhoseOpenerClosedMeanwhileIsDropped) {
  Shown();
  CardKey(kVkR, kCtrl);
  controller_.OnBrowserWindowClosing(kBrowser);
  Run();
  EXPECT_TRUE(commands_.calls.empty());
}

// A second Peek replaces the first before the key runs: neither
// is reloaded, nor the opener.
TEST_F(PeekPageCommandTest, AKeyOfAReplacedPeekIsDropped) {
  Shown();
  CardKey(kVkR, kCtrl);
  controller_.OnPeekCreated(kPeek2, kBrowser, 1, false);
  Run();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek2));
}

// With the keyboard in the sidebar (the key comes with
// the presented instance's id) Reload and the developer tools act on the
// shown Peek; with the Peek hidden (another tab shown), on the instance.
TEST_F(PeekPageCommandTest, KeysFromTheSidebarActOnTheShownPeek) {
  const ShellId shell = Shown();
  ShellKey(shell, kVkR, kCtrl, kBrowser);
  ShellKey(shell, kVkF12, 0, kBrowser);
  ShellKey(shell, kVkR, kCtrl, 0);
  Run();
  EXPECT_EQ(
      commands_.calls,
      (std::vector<std::string>{"reload 900", "exec 900 40237", "reload 900"}));
  commands_.calls.clear();
  Activate(2);
  ShellKey(shell, kVkR, kCtrl, kBrowser);
  ShellKey(shell, kVkF12, 0, kBrowser);
  Run();
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"reload 100", "exec 100 40237"}));
}

// The split partner's Peek is the target while the other pane is
// focused (Mac visiblePeek, BrowserState.swift:4883-4909).
TEST_F(PeekPageCommandTest, TheSplitPartnersPeekIsTheTarget) {
  const ShellId shell = Start();
  SetStrip(controller_, tabs_, 2,
           {{1, "https://t1/", "", "s9"},
            {2, "https://t2/", "", "s9"},
            {3, "https://t3/"}},
           {TabSplit{.id = "s9", .horizontal = false, .tabs = {1, 2}}});
  Run();
  tabs_.windows[kPeek] = PeekTab();
  Announce(kPeek, 1);
  commands_.calls.clear();
  ShellKey(shell, kVkR, kCtrl, kBrowser);
  Run();
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"reload 900"}));
}

// Ctrl+U in the card opens the Peek page's source in a new tab of
// the opener's Browser (a Linux choice); the Peek stays. Ctrl+Shift+Delete
// runs on the opener's Browser (a Linux choice). Never in the Peek Browser.
TEST_F(PeekPageCommandTest, ViewSourceAndClearDataInTheCard) {
  Shown();
  CardKey(kVkU, kCtrl);
  CardKey(kVkDelete, kCtrl | kShift);
  Run();
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{
                                 "new_tab 100 'view-source:https://peeked/'",
                                 "exec 100 40013"}));
  EXPECT_TRUE(closed_.empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
}

// A Peek that has committed nothing has no source to show.
TEST_F(PeekPageCommandTest, ViewSourceOfAPeekWithoutAnAddressOpensNothing) {
  Shown();
  tabs_.windows[kPeek].items[0].url.clear();
  tabs_.windows[kPeek].items[0].visible_url = "https://loading/";
  CardKey(kVkU, kCtrl);
  Run();
  EXPECT_TRUE(commands_.calls.empty());
}

// Mac SpaceSessionController+Actions.swift:283-320: Ctrl+D
// in the card bookmarks the Peek's page by address and title, once; the
// opener's tab is not bound. From the sidebar the same.
TEST_F(PeekPageCommandTest, CtrlDBookmarksThePeeksPageOnce) {
  const ShellId shell = Shown();
  ShellKey(shell, kVkD, kCtrl);
  Run();
  ShellKey(shell, kVkD, kCtrl);
  ShellKey(shell, kVkD, kCtrl, kBrowser);
  Run();
  const std::vector<BookmarkNode>& tree =
      source_.bookmarks.Tree("default-space");
  ASSERT_EQ(tree.size(), 1u);
  EXPECT_EQ(tree[0].url, "https://peeked/");
  EXPECT_EQ(tree[0].title, "Peeked");
  for (const std::string& call : tabs_.calls) {
    EXPECT_FALSE(call.starts_with("tag ")) << call;
  }
}

// Ctrl+Alt+R with a Peek shown is taken
// and does nothing, in the card and from the sidebar; the menu's Reader row
// is disabled.
TEST_F(PeekPageCommandTest, NoReaderViewWhileAPeekIsShown) {
  std::vector<std::string> sent;
  controller_.SetReaderPorts(
      [&sent](const std::string& type, const std::string& /*payload*/) {
        sent.push_back(type);
        return true;
      },
      [] { return int64_t{0}; }, [](int64_t /*window*/) {});
  const ShellId shell = Shown();
  CardKey(kVkR, kCtrl | kAlt);
  ShellKey(shell, kVkR, kCtrl | kAlt, kBrowser);
  Run();
  EXPECT_TRUE(sent.empty());
  EXPECT_TRUE(controller_.peek().IsPeek(kPeek));
  OpenAppMenu(shell);
  EXPECT_NE(MenuRow(shell, "app_toggle_reader").find("\"enabled\":false"),
            std::string::npos)
      << MenuRow(shell, "app_toggle_reader");
}

// Mac BrowserState.swift:4858-4860: with a Peek shown the menu's
// page rows are asked of the Peek's Browser and run on it; View Source does
// what Ctrl+U does; the other rows stay on the instance.
TEST_F(PeekPageCommandTest, TheMenusPageRowsActOnTheShownPeek) {
  const ShellId shell = Shown();
  OpenAppMenu(shell);
  EXPECT_NE(std::count(commands_.calls.begin(), commands_.calls.end(),
                       "enabled 900 37000"),
            0);
  EXPECT_EQ(std::count(commands_.calls.begin(), commands_.calls.end(),
                       "enabled 100 37000"),
            0);
  commands_.calls.clear();
  Choose(shell, "app_find");
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"exec 900 37000"}));
  OpenAppMenu(shell);
  commands_.calls.clear();
  Choose(shell, "app_view_source");
  EXPECT_EQ(
      commands_.calls,
      (std::vector<std::string>{"new_tab 100 'view-source:https://peeked/'"}));
  OpenAppMenu(shell);
  commands_.calls.clear();
  Choose(shell, "app_task_manager");
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"exec 100 40006"}));
}

// A key the user gave a Chromium command runs it in the card as the menu's
// row does: Find on the shown Peek, View Source of its page; the old Ctrl+U
// then runs nothing (accelerator_table.cc).
TEST_F(PeekPageCommandTest, AChromiumCommandsNewKeyActsAsItsMenuRow) {
  host_.chromium_accelerators =
      R"([{"command":35002,"vk":85,"ctrl":true,"shift":false,"alt":false,)"
      R"("reserved":false}])";
  Shown();
  controller_.SetShortcutOverrides(
      {{37000, {ShortcutOverride::Kind::kCustom, {'F', kCtrl | kShift}}},
       {35002, {ShortcutOverride::Kind::kCustom, {kVkU, kCtrl | kAlt}}}});
  CardKey('F', kCtrl | kShift);
  CardKey(kVkU, kCtrl | kAlt);
  CardKey(kVkU, kCtrl);
  Run();
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{
                                 "exec 900 37000",
                                 "new_tab 100 'view-source:https://peeked/'"}));
}

// The Peek closes while the menu is open: the row runs on the
// instance, as without a Peek.
TEST_F(PeekPageCommandTest, AMenuRowAfterThePeekClosedRunsOnTheInstance) {
  const ShellId shell = Shown();
  OpenAppMenu(shell);
  controller_.OnBrowserWindowClosing(kPeek);
  Run();
  commands_.calls.clear();
  Choose(shell, "app_find");
  EXPECT_EQ(commands_.calls, (std::vector<std::string>{"exec 100 37000"}));
}

// The sidebar's address follows the shown Peek.
class PeekAddressTest : public PeekPageCommandTest {
 protected:
  // The nav slice of the last state the page of `shell` was sent that has
  // one ("" for none).
  // The last nav slice posted to `shell`'s page as compact JSON with sorted
  // keys, "" for none.
  std::string LastNav(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::optional<base::Value> nav =
          host_.posts[i].shell == shell ? StateSlice(host_.posts[i].json, "nav")
                                        : std::nullopt;
      if (nav) {
        return Canonical(*nav);
      }
    }
    return "";
  }
  // The Peek Browser's page now at `url` (OnWindowChanged of its own id).
  void PeekGoesTo(const std::string& url) {
    tabs_.windows[kPeek].items[0].url = url;
    ViewOf view(kPeek, tabs_.windows[kPeek]);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
    Run();
  }
  static bool Has(const std::string& nav, const std::string& part) {
    return nav.find(part) != std::string::npos;
  }
  // The page asks for the address panel (the bar pressed, or Ctrl+L).
  void OpenPanel(ShellId shell) {
    controller_.OnShellPageMessage(
        shell, R"({"v":1,"type":"address_panel","text":"https://peeked/",)"
               R"("x":0,"y":0,"width":0})");
    Run();
  }
  // Enter in the open input panel with `text`.
  void SubmitPanel(ShellId shell, const std::string& text) {
    std::string id;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"kind\":\"input\"") != std::string::npos) {
        id = std::to_string(OverlayId(post.json));
      }
    }
    ASSERT_FALSE(id.empty());
    controller_.OnOverlayMessage(
        shell, (R"({"v":1,"type":"button","id":)" + id +
                R"(,"button":"submit","text":")" + text + R"("})")
                   .c_str());
    Run();
  }
};

// Mac SideAddressBar.swift:279-298, :591-600: with the Peek shown
// the slice carries its address and Copy Link's; the title, Back, Forward,
// loading and Reader stay the opener's (SidebarHeaderView.swift:832-865).
// Closed, the opener's address again.
TEST_F(PeekAddressTest, TheSliceCarriesTheShownPeeksAddress) {
  const ShellId shell = Shown();
  std::string nav = LastNav(shell);
  EXPECT_TRUE(Has(nav, R"("url":"https://peeked/")")) << nav;
  EXPECT_TRUE(Has(nav, R"("copy_url":"https://peeked/")")) << nav;
  EXPECT_FALSE(Has(nav, "Peeked")) << "the title is the opener's: " << nav;
  CardKey(kVkEscape, 0);
  Run();
  nav = LastNav(shell);
  EXPECT_FALSE(Has(nav, "peeked")) << nav;
}

// With the Peek shown the web header keeps the opener's
// page colour, as Mac's header stays bound to the opener tab
// (WebContentViewController.swift:593-600, :838-840; the Peek is a panel
// below the header row, PeekPanelController.swift:309-311, :346-351).
// Linux-differs: no load progress while the Peek is shown (the bar shows the
// Peek's address, the opener's progress under it would mislead).
TEST_F(PeekAddressTest, TheHeaderKeepsTheOpenersColourAndShowsNoProgress) {
  const ShellId shell = Start();
  ViewOf coloured(kBrowser, tabs_.windows[kBrowser]);
  coloured.SetPageColor(1, 0xFF1E3A5F);
  controller_.OnWindowChanged(coloured.view, WindowChangeReason::kPageColor);
  controller_.OnTabLoadProgress(kBrowser, 1, 0.5);
  Run();
  std::string nav = LastNav(shell);
  EXPECT_TRUE(Has(nav, R"("page_color":"#1e3a5f")")) << nav;
  EXPECT_TRUE(Has(nav, R"("progress":0.5)")) << nav;
  tabs_.windows[kPeek] = PeekTab();
  Announce(kPeek);
  nav = LastNav(shell);
  EXPECT_TRUE(Has(nav, R"("url":"https://peeked/")")) << nav;
  EXPECT_TRUE(Has(nav, R"("page_color":"#1e3a5f")")) << nav;
  EXPECT_TRUE(Has(nav, R"("progress":1)")) << nav;
  CardKey(kVkEscape, 0);
  Run();
  nav = LastNav(shell);
  EXPECT_TRUE(Has(nav, R"("progress":0.5)")) << nav;
}

// A key given to Copy URL copies the page in front, as Copy Link does: the
// shown Peek's address (Mac BrowserState.swift:4897-4903), the opener's again
// once it closed.
TEST_F(PeekAddressTest, CopyUrlKeyPostsTheShownPeeksAddress) {
  const ShellId shell = Shown();
  controller_.SetShortcutOverrides(
      {{kCommandIdCopyUrl,
        {ShortcutOverride::Kind::kCustom, {'Y', kCtrl | kAlt}}}});
  const auto copies = [&] {
    std::vector<std::string> found;
    for (const auto& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("\"type\":\"copy_url\"") != std::string::npos) {
        found.push_back(post.json);
      }
    }
    return found;
  };
  host_.posts.clear();
  CardKey('Y', kCtrl | kAlt);
  Run();
  ASSERT_EQ(1u, copies().size());
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"copy_url","text":"https://peeked/"})",
                     copies()[0]));
  CardKey(kVkEscape, 0);
  Run();
  ViewOf opener(kBrowser, tabs_.windows[kBrowser]);
  controller_.OnWindowChanged(opener.view, WindowChangeReason::kTabs);
  Run();
  host_.posts.clear();
  ShellKey(shell, 'Y', kCtrl | kAlt, kBrowser);
  Run();
  ASSERT_EQ(1u, copies().size());
  EXPECT_EQ(std::string::npos, copies()[0].find("peeked")) << copies()[0];
}

// The Peek's own navigation is sent at once.
TEST_F(PeekAddressTest, ThePeeksNavigationIsSent) {
  const ShellId shell = Shown();
  PeekGoesTo("https://next/");
  EXPECT_TRUE(Has(LastNav(shell), R"("url":"https://next/")"))
      << LastNav(shell);
}

// A hidden Peek's navigation sends nothing; shown again, the slice
// has its latest address.
TEST_F(PeekAddressTest, AHiddenPeeksAddressWaitsUntilItIsShown) {
  const ShellId shell = Shown();
  Activate(2);
  EXPECT_FALSE(Has(LastNav(shell), "peeked")) << LastNav(shell);
  const size_t posts = host_.posts.size();
  PeekGoesTo("https://later/");
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    EXPECT_FALSE(Has(host_.posts[i].json, "later")) << host_.posts[i].json;
  }
  Activate(1);
  EXPECT_TRUE(Has(LastNav(shell), R"("url":"https://later/")"))
      << LastNav(shell);
}

// Small choice 1: the "Not secure" cue describes the Peek's page.
TEST_F(PeekAddressTest, TheCueDescribesThePeek) {
  const ShellId shell = Shown();
  tabs_.not_secure[kPeek] = "http";
  PeekGoesTo("http://plain/");
  EXPECT_TRUE(Has(LastNav(shell), R"("not_secure":"http")")) << LastNav(shell);
  CardKey(kVkEscape, 0);
  Run();
  EXPECT_TRUE(Has(LastNav(shell), R"("not_secure":"")")) << LastNav(shell);
}

// Mac PeekPanelController.swift:567-572, :585-595: the keyboard
// given back to the content (the page's focus_content, the panel's end)
// goes to the shown Peek; with none, to the instance as before.
TEST_F(PeekAddressTest, FocusContentGivesTheKeyboardToTheShownPeek) {
  const ShellId shell = Shown();
  TakePanels();
  host_.focus_log.clear();
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"focus_content"})");
  Run();
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_EQ(TakePanels(), (std::vector<std::string>{"focus:1:900"}));
  Activate(2);
  TakePanels();
  host_.focus_log.clear();
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"focus_content"})");
  Run();
  EXPECT_EQ(host_.focus_log, (std::vector<std::string>{"instance"}));
  EXPECT_TRUE(TakePanels().empty());
}

// Through the controller: the panel opened over the Peek
// navigates it, and closes when the Peek closes under it.
TEST_F(PeekAddressTest, ThePanelOverThePeekNavigatesItAndGoesWithIt) {
  const ShellId shell = Shown();
  OpenPanel(shell);
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  SubmitPanel(shell, "example.com");
  EXPECT_EQ(tabs_.CountCalls("navigate 900 example.com"), 1);
  EXPECT_EQ(tabs_.CountCalls("navigate 100"), 0);
  OpenPanel(shell);
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  controller_.OnBrowserWindowClosing(kPeek);
  EXPECT_FALSE(controller_.overlay().InputPanelOpen(shell));
}

// The Peek navigates under the open panel: the panel is not sent
// again (its text stays the user's), the submission goes to the same Peek,
// and the slice already has the Peek's latest address.
TEST_F(PeekAddressTest, ThePeekNavigatingUnderThePanelKeepsItsTarget) {
  const ShellId shell = Shown();
  OpenPanel(shell);
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  const size_t overlay_posts = port_.posts.size();
  PeekGoesTo("https://next/");
  for (size_t i = overlay_posts; i < port_.posts.size(); ++i) {
    EXPECT_EQ(port_.posts[i].json.find("\"kind\":\"input\""), std::string::npos)
        << port_.posts[i].json;
  }
  EXPECT_TRUE(Has(LastNav(shell), R"("url":"https://next/")"))
      << LastNav(shell);
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  SubmitPanel(shell, "example.com");
  EXPECT_EQ(tabs_.CountCalls("navigate 900 example.com"), 1);
}

// With the Peek hidden, the panel (Ctrl+L or the bar) aims at the
// presented instance again.
TEST_F(PeekAddressTest, WithThePeekHiddenThePanelAimsAtTheInstance) {
  const ShellId shell = Shown();
  Activate(2);
  OpenPanel(shell);
  ASSERT_TRUE(controller_.overlay().InputPanelOpen(shell));
  SubmitPanel(shell, "example.com");
  EXPECT_EQ(tabs_.CountCalls("navigate 900"), 0);
  EXPECT_EQ(tabs_.CountCalls("navigate 100 example.com"), 1);
}

// A Peek in a Space the window does not present never reaches a
// slice.
TEST_F(PeekAddressTest, APeekOfASpaceNotPresentedSendsNoSlice) {
  source_.spaces.push_back(StyledSpace("s2"));
  const ShellId shell = Shown();
  bool handled = false;
  controller_.OnShellKey(shell, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  Run();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  Run();
  ASSERT_EQ(host_.presented_now[shell], 200);
  const size_t posts = host_.posts.size();
  PeekGoesTo("https://far/");
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    EXPECT_FALSE(Has(host_.posts[i].json, "far")) << host_.posts[i].json;
  }
}

}  // namespace
}  // namespace phi_client
