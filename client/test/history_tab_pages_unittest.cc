// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The History tabs' page panels (HistoryTabPages) against the fake shell
// host's page panel calls (shell header rule 58). Mac: a tab on the History
// route shows the native page over its pane (WebContentViewController.swift:
// 1711-1791, :1964-2001), dropped when it leaves the route (:2056-2066).

#include "client/history_tab_pages.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/history_route.h"
#include "client/test/fake_shell_host.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int64_t kBrowser = 100;
constexpr int64_t kOtherSpace = 200;
constexpr char kHistory[] = "chrome://history/";
constexpr char kPage[] = "http://127.0.0.1:8000/a.html";

// Page panels made and shown as shell header rule 58 says.
void UsePagePanels(FakeShellHost& host) {
  host.next_page_panel = 1;
  host.show_page_panel_by_rule = true;
}

// What the module tells its observer, in order.
class RecordingObserver final : public HistoryPanelObserver {
 public:
  void OnHistoryPanelMade(ShellId, int32_t panel, int64_t, TabPage) override {
    log.push_back("made:" + std::to_string(panel));
  }
  void OnHistoryPanelGone(int32_t panel) override {
    log.push_back("gone:" + std::to_string(panel));
  }
  void OnHistoryPanelRoute(int32_t panel, HistoryRoute route) override {
    log.push_back("route:" + std::to_string(panel) +
                  (route == HistoryRoute::kArchived ? ":archived" : ":visits"));
  }
  std::vector<std::string> log;
};

class HistoryTabPagesTest : public testing::Test {
 protected:
  HistoryTabPagesTest() : pages_(host_, &observer_) {
    UsePagePanels(host_);
    shell_ = host_.CreateShell(800, 600);
    host_.presented_now[shell_] = kBrowser;
  }

  // `window` holds tab 1 at `url_1` and tab 2 at `url_2`.
  void Tabs(int64_t window,
            const std::string& url_1,
            const std::string& url_2 = kPage) {
    pages_.OnWindowTabs(shell_, window, {{1, url_1}, {2, url_2}});
  }
  // `window` presented with `on_screen`, the first of them the focused tab
  // unless `focused` says another; `keyboard`: nothing else holds the
  // keyboard (the overlay, a field of the shell page).
  void Focus(int64_t window,
             const std::vector<int32_t>& on_screen,
             int32_t focused = -1,
             bool keyboard = true) {
    host_.presented_now[shell_] = window;
    if (focused < 0) {
      focused = on_screen.empty() ? 0 : on_screen[0];
    }
    pages_.OnFocus(shell_, window, /*off_the_record=*/false, focused, on_screen,
                   keyboard);
  }
  std::string S() const { return std::to_string(shell_); }
  std::string Create(int32_t panel) const {
    return "create:" + S() + ":history.html:" + std::to_string(panel);
  }
  std::string Show(int32_t panel,
                   int64_t window,
                   int32_t tab,
                   bool focus = true) const {
    return "show:" + S() + ":" + std::to_string(panel) + ":" +
           std::to_string(window) + ":" + std::to_string(tab) +
           (focus ? ":0:focus" : ":0:nofocus");
  }
  std::string Destroy(int32_t panel) const {
    return "destroy:" + S() + ":" + std::to_string(panel);
  }
  using Log = std::vector<std::string>;

  FakeShellHost host_;
  RecordingObserver observer_;
  HistoryTabPages pages_;
  ShellId shell_ = 0;
};

// Mac :1990-2001: a tab on the route alone on screen: one panel loading the
// History page, shown over that tab with the keyboard, as the focused
// tab's page (Mac focusWebContent :768-785).
TEST_F(HistoryTabPagesTest, ARouteTabOnScreenGetsAPanelShownOverIt) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

// A tab that is not on the route gets nothing.
TEST_F(HistoryTabPagesTest, ATabOffTheRouteGetsNothing) {
  Tabs(kBrowser, kPage);
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// The panel is made when the tab is first on screen, not before.
TEST_F(HistoryTabPagesTest, ARouteTabNotOnScreenGetsNoPanelYet) {
  Tabs(kBrowser, kPage, kHistory);
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Mac :1928-1931: no native page off the record.
TEST_F(HistoryTabPagesTest, OffTheRecordNothingIsMadeOrShown) {
  Tabs(kBrowser, kHistory);
  pages_.OnFocus(shell_, kBrowser, /*off_the_record=*/true, 1, {1}, true);
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Rule 58: the framework hides the panel when its tab leaves the screen and
// never shows it again; the module shows the same panel again when the tab
// is back (Mac :625-628 runs the decision on every tab switch).
TEST_F(HistoryTabPagesTest, ATabSwitchAwayAndBackShowsTheSamePanelAgain) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  Focus(kBrowser, {2});
  EXPECT_TRUE(host_.page_panel_log.empty());
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// Later changes that leave what is on screen as it was call nothing.
TEST_F(HistoryTabPagesTest, TheSameFocusAgainCallsNothing) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// A Space switch: another instance presented, then this one again.
TEST_F(HistoryTabPagesTest, ASpaceSwitchAwayAndBackShowsTheSamePanelAgain) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  pages_.OnWindowTabs(shell_, kOtherSpace, {{7, kPage}});
  Focus(kOtherSpace, {7});
  EXPECT_TRUE(host_.page_panel_log.empty());
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// A Space switch to a Space that has its own History tab: its own panel.
TEST_F(HistoryTabPagesTest, EachSpacesHistoryTabHasItsOwnPanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  pages_.OnWindowTabs(shell_, kOtherSpace, {{7, kHistory}});
  Focus(kOtherSpace, {7});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1),
                                       Create(2), Show(2, kOtherSpace, 7)}));
}

// Mac :1975-1987: in a split each pane on the route shows its own page;
// the other pane is untouched.
TEST_F(HistoryTabPagesTest, ASplitShowsThePanelOverTheRoutePaneOnly) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1, 2});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

TEST_F(HistoryTabPagesTest, ASplitOfTwoRouteTabsShowsTwoPanels) {
  Tabs(kBrowser, kHistory, "chrome://history/?q=x");
  Focus(kBrowser, {1, 2});
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1), Create(2),
                 Show(2, kBrowser, 2, /*focus=*/false)}));
}

// The split dissolved with the route tab still the focused one: shown
// again (the framework moves it, but a call costs nothing and the module
// cannot tell a move from a hide).
TEST_F(HistoryTabPagesTest, ASplitDissolvedShowsTheRouteTabsPanelAgain) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1, 2});
  host_.page_panel_log.clear();
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// Mac :1727-1730, :2056-2066: the address leaves the route: the panel goes;
// it comes back (Back, typing it): a new panel.
TEST_F(HistoryTabPagesTest, LeavingTheRouteDestroysAndComingBackMakesANew) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  Tabs(kBrowser, kPage);
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Destroy(1)}));
  host_.page_panel_log.clear();
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(2), Show(2, kBrowser, 1)}));
}

// The page is made with the sub-page its address names (Mac
// HistoryRoute.swift:22-35, NativeHistoryViewController.swift:22-25): the
// observer is told it right after the panel is made.
TEST_F(HistoryTabPagesTest, APanelMadeAtTheArchivedAddressIsToldArchived) {
  Tabs(kBrowser, "chrome://history/archived");
  Focus(kBrowser, {1});
  EXPECT_EQ(observer_.log, (Log{"made:1", "route:1:archived"}));
}

TEST_F(HistoryTabPagesTest, APanelMadeAtTheVisitsAddressIsToldVisits) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  EXPECT_EQ(observer_.log, (Log{"made:1", "route:1:visits"}));
}

// Linux differs from Mac's new controller per page (ensureNativePageController
// :1933-1951): the tab keeps its
// panel while its address stays on the route, and the page is told the
// sub-page the new address names.
TEST_F(HistoryTabPagesTest, VisitsToArchivedKeepsThePanelAndTellsArchived) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  observer_.log.clear();
  Tabs(kBrowser, "chrome://history/archived");
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
  EXPECT_EQ(observer_.log, (Log{"route:1:archived"}));
  observer_.log.clear();
  Tabs(kBrowser, kHistory);
  EXPECT_EQ(observer_.log, (Log{"route:1:visits"}));
}

// A tab whose panel is not made yet is told nothing until it is made.
TEST_F(HistoryTabPagesTest, ARouteChangeBeforeThePanelTellsNothing) {
  Tabs(kBrowser, kPage, kHistory);
  Tabs(kBrowser, kPage, "chrome://history/archived");
  EXPECT_TRUE(observer_.log.empty());
  Focus(kBrowser, {2});
  EXPECT_EQ(observer_.log, (Log{"made:1", "route:1:archived"}));
}

// A query or a fragment within one sub-page tells nothing new.
TEST_F(HistoryTabPagesTest, AQueryOrFragmentWithinASubPageTellsNothing) {
  Tabs(kBrowser, "chrome://history/archived");
  Focus(kBrowser, {1});
  observer_.log.clear();
  Tabs(kBrowser, "chrome://history/archived?q=fox");
  Tabs(kBrowser, "chrome://history/archived#top");
  EXPECT_TRUE(observer_.log.empty());
}

// Another address on the same route keeps the panel.
TEST_F(HistoryTabPagesTest, AnotherVisitsAddressKeepsThePanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  Tabs(kBrowser, "chrome://history/?q=fox");
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// The tab closes (or leaves the Browser): its panel goes.
TEST_F(HistoryTabPagesTest, TheTabClosingDestroysItsPanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  pages_.OnWindowTabs(shell_, kBrowser, {{2, kPage}});
  EXPECT_EQ(host_.page_panel_log, (Log{Destroy(1)}));
}

// The same for a tab of a Space the window does not present.
TEST_F(HistoryTabPagesTest, ATabClosingInAnotherSpaceDestroysItsPanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  pages_.OnWindowTabs(shell_, kOtherSpace, {{7, kPage}});
  Focus(kOtherSpace, {7});
  host_.page_panel_log.clear();
  pages_.OnWindowTabs(shell_, kBrowser, {{2, kPage}});
  EXPECT_EQ(host_.page_panel_log, (Log{Destroy(1)}));
}

// A tab moved to another Browser: the old record goes with the old
// Browser's snapshot, whichever snapshot comes first.
TEST_F(HistoryTabPagesTest, ATabMovedToAnotherBrowserKeepsOnePanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  pages_.OnWindowTabs(shell_, kOtherSpace, {{1, kHistory}});
  pages_.OnWindowTabs(shell_, kBrowser, {{2, kPage}});
  EXPECT_TRUE(host_.page_panel_log.empty());
  Focus(kOtherSpace, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kOtherSpace, 1)}));
}

// The Browser closing destroys its tabs' panels.
TEST_F(HistoryTabPagesTest, TheBrowserClosingDestroysItsPanels) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  pages_.OnBrowserClosing(kBrowser);
  EXPECT_EQ(host_.page_panel_log, (Log{Destroy(1)}));
  host_.page_panel_log.clear();
  pages_.OnBrowserClosing(kBrowser);
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Rule 58: the framework destroys a shell's panels with it, without a
// callback: nothing is called with the dead shell afterwards.
TEST_F(HistoryTabPagesTest, AClosedShellsPanelsAreForgotten) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.dead.insert(shell_);
  pages_.OnShellClosed(shell_);
  pages_.OnBrowserClosing(kBrowser);
  pages_.OnWindowTabs(shell_, kBrowser, {});
  pages_.OnFocus(shell_, kBrowser, false, 1, {1}, true);
  EXPECT_FALSE(pages_.Focus(shell_, 1));
  EXPECT_EQ(host_.dead_id_calls, 0);
}

// The page of a panel acts on its own tab (Mac NativeHistoryViewController.
// swift:28-34 hostTab): the panel's Browser and tab, until the panel goes.
TEST_F(HistoryTabPagesTest, APanelLeadsToItsTabUntilItGoes) {
  Tabs(kBrowser, kPage, kHistory);
  Focus(kBrowser, {2});
  const std::optional<HistoryTabPages::PanelTab> found = pages_.TabOfPanel(1);
  ASSERT_TRUE(found.has_value());
  const HistoryTabPages::PanelTab tab =
      found.value_or(HistoryTabPages::PanelTab{});
  EXPECT_EQ(tab.shell, shell_);
  EXPECT_EQ(tab.window, kBrowser);
  EXPECT_EQ(tab.tab, 2);
  EXPECT_FALSE(pages_.TabOfPanel(2).has_value());
  EXPECT_FALSE(pages_.TabOfPanel(0).has_value());
  // The tab leaves the route: its panel leads nowhere.
  Tabs(kBrowser, kPage, kPage);
  EXPECT_FALSE(pages_.TabOfPanel(1).has_value());
}

// The live panels of a Browser's tabs, which the Browser's favicon
// notices reach.
TEST_F(HistoryTabPagesTest, ABrowsersPanelsAreThoseOfItsTabs) {
  Tabs(kBrowser, kHistory, kHistory);
  EXPECT_TRUE(pages_.PanelsOf(kBrowser).empty());  // None on screen yet.
  Focus(kBrowser, {1, 2});
  EXPECT_EQ(pages_.PanelsOf(kBrowser), (std::vector<int32_t>{1, 2}));
  EXPECT_TRUE(pages_.PanelsOf(kBrowser + 1).empty());
  Tabs(kBrowser, kPage, kHistory);
  EXPECT_EQ(pages_.PanelsOf(kBrowser), (std::vector<int32_t>{2}));
}

// A closed shell's panels lead nowhere.
TEST_F(HistoryTabPagesTest, AClosedShellsPanelLeadsNowhere) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  ASSERT_TRUE(pages_.TabOfPanel(1).has_value());
  host_.dead.insert(shell_);
  pages_.OnShellClosed(shell_);
  EXPECT_FALSE(pages_.TabOfPanel(1).has_value());
}

// Rule 58: a false answer (the tab not on screen for the framework) leaves
// the panel not shown; the next change of the window tries again, and
// nothing else does.
TEST_F(HistoryTabPagesTest, ARefusedShowIsTriedAgainAtTheNextChangeOnly) {
  Tabs(kBrowser, kHistory);
  host_.page_panel_off_screen.insert(1);
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
  EXPECT_FALSE(pages_.Focus(shell_, 1));
  host_.page_panel_off_screen.clear();
  host_.page_panel_log.clear();
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// A refused Create (rule 58: 0, nothing made) is tried again at the next
// change.
TEST_F(HistoryTabPagesTest, ARefusedCreateIsTriedAgainAtTheNextChange) {
  Tabs(kBrowser, kHistory);
  host_.create_page_panel_ok = false;
  Focus(kBrowser, {1});
  EXPECT_TRUE(host_.page_panel_log.empty());
  host_.create_page_panel_ok = true;
  Focus(kBrowser, {1});
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

// Mac focusWebContent (:775-785): the keyboard goes to the focused tab's
// shown page.
TEST_F(HistoryTabPagesTest, FocusGivesTheFocusedTabsShownPanelTheKeyboard) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  host_.page_panel_log.clear();
  EXPECT_TRUE(pages_.Focus(shell_, 1));
  EXPECT_EQ(host_.page_panel_log, (Log{"focus:" + S() + ":1"}));
}

// Mac :776-781: only the focused tab's; the other pane's panel does not
// take it.
TEST_F(HistoryTabPagesTest, FocusLeavesAnotherPanesPanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1, 2});
  host_.page_panel_log.clear();
  EXPECT_FALSE(pages_.Focus(shell_, 2));
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// A panel hidden by the framework (its tab switched away) takes nothing.
TEST_F(HistoryTabPagesTest, FocusLeavesAHiddenPanel) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1});
  Focus(kBrowser, {2});
  host_.page_panel_log.clear();
  EXPECT_FALSE(pages_.Focus(shell_, 1));
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Every host call may re-enter (rule 58): a module call from inside Create
// leaves a consistent state.
TEST_F(HistoryTabPagesTest, ACallFromInsideCreateIsSafe) {
  Tabs(kBrowser, kHistory, kHistory);
  host_.on_create_page_panel = [this](ShellId, int32_t panel) {
    if (panel == 1) {
      pages_.OnWindowTabs(shell_, kBrowser, {{2, kHistory}});
    }
  };
  Focus(kBrowser, {1, 2});
  host_.on_create_page_panel = nullptr;
  EXPECT_EQ(host_.dead_page_panel_calls, 0);
  EXPECT_EQ(host_.page_panels.size(), 1u);
}

// Answer A: a panel over the pane that is not the focused tab's is shown
// without the keyboard (Mac :776-781).
TEST_F(HistoryTabPagesTest, AnUnfocusedPanesPanelIsShownWithoutTheKeyboard) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1, 2}, /*focused=*/2);
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1, /*focus=*/false)}));
}

// Answer A: the focused tab made the other pane's tab of the split: its
// panel takes the keyboard.
TEST_F(HistoryTabPagesTest, TheFocusMovingToTheRoutePaneGivesItTheKeyboard) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1, 2}, /*focused=*/2);
  host_.page_panel_log.clear();
  Focus(kBrowser, {1, 2}, /*focused=*/1);
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// Answer A: the overlay (or a field of the shell page) holding the keyboard
// keeps it: the panel is shown without it.
TEST_F(HistoryTabPagesTest, TheOverlayKeepsTheKeyboard) {
  Tabs(kBrowser, kHistory);
  Focus(kBrowser, {1}, /*focused=*/1, /*keyboard=*/false);
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1, /*focus=*/false)}));
}

// The downloads page over a tab on the downloads route (Mac isDownloadsURL,
// CommandDispatcher.swift:80-83; the page is Linux's own, as Mac's All
// Downloads list, AllDownloadsListView.swift), made, shown, moved and
// destroyed by the same rules as the History page. The observer is told
// which page each panel shows.
class RecordingPanelObserver : public HistoryPanelObserver {
 public:
  void OnHistoryPanelMade(ShellId shell,
                          int32_t panel,
                          int64_t window,
                          TabPage page) override {
    log.push_back("made:" + std::to_string(panel) + ":" +
                  std::to_string(window) + ":" +
                  (page == TabPage::kDownloads ? "downloads" : "history"));
  }
  void OnHistoryPanelGone(int32_t panel) override {
    log.push_back("gone:" + std::to_string(panel));
  }
  void OnHistoryPanelRoute(int32_t panel, HistoryRoute route) override {
    log.push_back("route:" + std::to_string(panel) +
                  (route == HistoryRoute::kArchived ? ":archived" : ":visits"));
  }
  std::vector<std::string> log;
};

constexpr char kDownloads[] = "chrome://downloads/";

class DownloadsTabPagesTest : public HistoryTabPagesTest {
 protected:
  DownloadsTabPagesTest() : observed_(host_, &observer_) {}
  void ObservedTabs(const std::string& url_1,
                    const std::string& url_2 = kPage) {
    observed_.OnWindowTabs(shell_, kBrowser, {{1, url_1}, {2, url_2}});
  }
  void ObservedFocus(const std::vector<int32_t>& on_screen,
                     bool off_the_record = false) {
    observed_.OnFocus(shell_, kBrowser, off_the_record, on_screen[0], on_screen,
                      true);
  }
  std::string CreateDownloads(int32_t panel) const {
    return "create:" + S() + ":downloads.html:" + std::to_string(panel);
  }

  RecordingPanelObserver observer_;
  HistoryTabPages observed_;
};

TEST_F(DownloadsTabPagesTest, ADownloadsTabOnScreenGetsTheDownloadsPage) {
  ObservedTabs(kDownloads);
  ObservedFocus({1});
  EXPECT_EQ(host_.page_panel_log,
            (Log{CreateDownloads(1), Show(1, kBrowser, 1)}));
  EXPECT_EQ(observer_.log, (Log{"made:1:100:downloads"}));
}

// A History tab and a downloads tab in one split: a panel over each pane,
// each with its own page.
TEST_F(DownloadsTabPagesTest, ASplitOfHistoryAndDownloadsShowsBothPages) {
  ObservedTabs(kHistory, kDownloads);
  ObservedFocus({1, 2});
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1), CreateDownloads(2),
                 Show(2, kBrowser, 2, /*focus=*/false)}));
  EXPECT_EQ(observer_.log, (Log{"made:1:100:history", "route:1:visits",
                                "made:2:100:downloads"}));
}

// Off the record: Chromium's own page shows; nothing is made.
TEST_F(DownloadsTabPagesTest, OffTheRecordNothingIsMade) {
  ObservedTabs(kDownloads);
  ObservedFocus({1}, /*off_the_record=*/true);
  EXPECT_TRUE(host_.page_panel_log.empty());
  EXPECT_TRUE(observer_.log.empty());
}

// From one page's route to the other's in one tab: the panel goes and one
// for the other page is made (Mac ensureNativePageController,
// WebContentViewController.swift:1933-1951), and back.
TEST_F(DownloadsTabPagesTest, HistoryToDownloadsAndBackMakesNewPanels) {
  ObservedTabs("chrome://history/");
  ObservedFocus({1});
  host_.page_panel_log.clear();
  ObservedTabs(kDownloads);
  ObservedFocus({1});
  EXPECT_EQ(host_.page_panel_log,
            (Log{Destroy(1), CreateDownloads(2), Show(2, kBrowser, 1)}));
  host_.page_panel_log.clear();
  ObservedTabs(kHistory);
  ObservedFocus({1});
  EXPECT_EQ(host_.page_panel_log,
            (Log{Destroy(2), Create(3), Show(3, kBrowser, 1)}));
  EXPECT_EQ(observer_.log, (Log{"made:1:100:history", "route:1:visits",
                                "gone:1", "made:2:100:downloads", "gone:2",
                                "made:3:100:history", "route:3:visits"}));
}

// Another address on the downloads route keeps the panel.
TEST_F(DownloadsTabPagesTest, AnotherDownloadsAddressKeepsThePanel) {
  ObservedTabs(kDownloads);
  ObservedFocus({1});
  host_.page_panel_log.clear();
  ObservedTabs("chrome://downloads/?q=a");
  ObservedFocus({1});
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Leaving the route, closing the tab, closing the Browser, closing the
// shell: the observer is told each panel is gone.
TEST_F(DownloadsTabPagesTest, EveryEndOfAPanelIsTold) {
  ObservedTabs(kDownloads, kDownloads);
  ObservedFocus({1});
  ObservedFocus({2});
  ObservedTabs(kPage, kDownloads);  // Tab 1 leaves the route.
  ObservedFocus({2});
  observed_.OnWindowTabs(shell_, kBrowser, {});  // Tab 2 closes.
  ObservedTabs(kDownloads);
  ObservedFocus({1});
  observed_.OnBrowserClosing(kBrowser);
  ObservedTabs(kDownloads);
  ObservedFocus({1});
  observed_.OnShellClosed(shell_);
  EXPECT_EQ(observer_.log, (Log{"made:1:100:downloads", "made:2:100:downloads",
                                "gone:1", "gone:2", "made:3:100:downloads",
                                "gone:3", "made:4:100:downloads", "gone:4"}));
}

}  // namespace
}  // namespace phi_client
