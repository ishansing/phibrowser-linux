// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The address panel module alone, driven through its interface
// with the shared fake of the narrow host it is given: that it stands
// without the shell controller. What the panel does for the user is proved
// through the controller (linux_shell_controller_tabs_unittest.cc and
// others); these show the module's own contract: the panel is for the
// Browser presented when it opened and acts only while that one still is, a
// query's results go to the panel of the Browser the query runs in and the
// same set once, a call out that re-enters leaves nothing
// dangling and acts on nothing old, a forgotten window's state is gone, and
// the owed new-tab panel. The expected behaviour is the code's before the
// module (60b0c2c:client/linux_shell_address.cc).

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/address_panel_ui.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/shell_json.h"
#include "client/tab_state.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;
constexpr int64_t kBrowser = 100;
constexpr int64_t kOther = 200;
// Peek Browsers shown over kBrowser.
constexpr int64_t kPeek = 900;
constexpr int64_t kPeek2 = 901;

class AddressPanelUiTest : public testing::Test {
 protected:
  AddressPanelUiTest() : host_(&port_), panel_(host_) {
    host_.presented[kShell] = kBrowser;
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
  }
  // A posted task owns its context: what a test left posted runs.
  void TearDown() override { host_.RunTasks(); }

  // A click on the address bar.
  void OpenUnderTheBar() {
    PageAction request;
    request.kind = PageActionKind::kAddressPanel;
    request.x = 8;
    request.y = 96;
    request.width = 460;
    panel_.Open(kShell, request);
  }
  void Query(const std::string& text) {
    OmniboxRequest request;
    request.kind = OmniboxRequest::Kind::kQuery;
    request.text = text;
    panel_.OnOmniboxRequest(kShell, request);
  }
  // The open panel's answer, as its page sends it (modal items are numbered
  // from 1: `id` is the panel's turn).
  void Answer(const std::string& members, int id = 1) {
    ASSERT_TRUE(host_.Overlay().InputPanelOpen(kShell));
    host_.Overlay().OnOverlayMessage(
        kShell, R"({"v":1,"type":"button","id":)" + std::to_string(id) +
                    R"(,"button":"submit")" + members + "}");
  }
  void Submit(const std::string& text) {
    Answer(R"(,"text":")" + text + R"(")");
  }
  void Pick(int line, int id = 1) {
    Answer(R"(,"text":"goo","line":)" + std::to_string(line), id);
  }
  // The window goes, as the controller's ForgetWindow tells it, the overlay
  // last.
  void CloseWindow() {
    host_.presented.erase(kShell);
    panel_.ForgetWindow(kShell);
    host_.Overlay().OnShellGone(kShell);
  }
  int ResultPosts() const {
    int count = 0;
    for (const auto& post : port_.posts) {
      if (post.json.find("omnibox_results") != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  bool PostedClosed() const {
    const std::string closed =
        std::to_string(kShell) + " " + MakeAddressPanelStateMessage(false);
    for (const std::string& post : host_.page_posts) {
      if (post == closed) {
        return true;
      }
    }
    return false;
  }
  static std::string B(int64_t browser) { return std::to_string(browser); }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  AddressPanelUi panel_;
};

TEST_F(AddressPanelUiTest, TheSubmittedTextGoesToTheBrowserItOpenedFor) {
  OpenUnderTheBar();
  ASSERT_TRUE(panel_.IsOpen(kShell));
  Submit("example.com");
  EXPECT_EQ(
      host_.tabs.calls,
      (std::vector<std::string>{"navigate " + B(kBrowser) + " example.com"}));
  EXPECT_TRUE(PostedClosed());
  host_.RunTasks();
  EXPECT_EQ(host_.focused_content, (std::vector<ShellId>{kShell}));
}

TEST_F(AddressPanelUiTest,
       ASubmissionAfterAnotherBrowserIsPresentedGoesNowhere) {
  OpenUnderTheBar();
  host_.presented[kShell] = kOther;
  Submit("example.com");
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_TRUE(host_.commands.calls.empty());
  // The panel still ends: the page's bar learns it, and a late focus task
  // finds another Browser presented.
  EXPECT_TRUE(PostedClosed());
  host_.RunTasks();
  EXPECT_TRUE(host_.focused_content.empty());
}

TEST_F(AddressPanelUiTest, APickedLineGoesOnlyToTheBrowserItsQueryRanIn) {
  OpenUnderTheBar();
  Query("goo");
  host_.presented[kShell] = kOther;
  Pick(0);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  // Closing stops the query where it ran.
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_stop " + B(kBrowser)), 1);

  host_.presented[kShell] = kBrowser;
  OpenUnderTheBar();
  Query("goo");
  Pick(2, /*id=*/2);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) + " 2 current"),
            1);
}

TEST_F(AddressPanelUiTest, ARowIsDeletedInTheBrowserItsQueryRunsIn) {
  OpenUnderTheBar();
  OmniboxRequest remove;
  remove.kind = OmniboxRequest::Kind::kDelete;
  remove.line = 3;
  panel_.OnOmniboxRequest(kShell, remove);  // No query runs: nothing.
  Query("goo");
  host_.presented[kShell] = kOther;
  panel_.OnOmniboxRequest(kShell, remove);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_delete"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_delete " + B(kBrowser) + " 3"), 1);
}

TEST_F(AddressPanelUiTest, AQuerysResultsForAnotherBrowserAreDropped) {
  host_.attached[kOther] = kShell;  // The window holds it too.
  OpenUnderTheBar();
  Query("goo");
  ASSERT_EQ(host_.tabs.CountCalls("omnibox_start " + B(kBrowser)), 1);
  panel_.OnOmniboxResults(kOther, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(ResultPosts(), 0);
  panel_.OnOmniboxResults(kBrowser, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(ResultPosts(), 1);
}

TEST_F(AddressPanelUiTest, TheSameResultSetTwiceIsPostedOnce) {
  OpenUnderTheBar();
  Query("goo");
  const char* set = R"({"input":"goo","matches":[]})";
  panel_.OnOmniboxResults(kBrowser, set);
  panel_.OnOmniboxResults(kBrowser, set);
  EXPECT_EQ(ResultPosts(), 1);
  // A new query forgets the last set.
  Query("goog");
  panel_.OnOmniboxResults(kBrowser, set);
  EXPECT_EQ(ResultPosts(), 2);
}

TEST_F(AddressPanelUiTest,
       AnotherBrowserPresentedDuringTheEnginesCallActsOnNone) {
  host_.tabs.keyword_urls["k|q"] = "https://engine/?q=q";
  OpenUnderTheBar();
  host_.tabs.on_call = [this](const std::string& call) {
    if (call.rfind("keyword_url", 0) == 0) {
      host_.presented[kShell] = kOther;
    }
  };
  Answer(R"(,"text":"q","keyword":"k")");
  EXPECT_EQ(host_.tabs.CountCalls("keyword_url " + B(kBrowser)), 1);
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_TRUE(PostedClosed());
}

TEST_F(AddressPanelUiTest, TheWindowGoingDuringTheNavigationEndsNothingMore) {
  OpenUnderTheBar();
  Query("goo");
  host_.tabs.on_call = [this](const std::string& call) {
    if (call.rfind("navigate", 0) == 0) {
      CloseWindow();
    }
  };
  Submit("example.com");
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kBrowser)), 1);
  // Nothing after the call out: no stop, no closed state, no focus task.
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_stop"), 0);
  EXPECT_FALSE(PostedClosed());
  EXPECT_TRUE(host_.tasks.empty());
}

TEST_F(AddressPanelUiTest, AForgottenWindowsLateResultAnswerAndTaskDoNothing) {
  OpenUnderTheBar();
  Query("goo");
  host_.tabs.calls.clear();
  CloseWindow();
  // The overlay answered the closing (kWindowClosing): nothing is stopped
  // or posted for the gone window.
  EXPECT_TRUE(host_.tabs.calls.empty());
  EXPECT_FALSE(PostedClosed());
  panel_.OnOmniboxResults(kBrowser, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(ResultPosts(), 0);
  // Even with the shell id live again and a panel open in it (ids are not
  // reused, shell rule 18, so this only shows the state went with the
  // window): no query of the old one runs, nothing is owed.
  host_.presented[kShell] = kBrowser;
  host_.Overlay().OnOverlayReady(kShell);
  OpenUnderTheBar();
  panel_.OnOmniboxResults(kBrowser, R"({"input":"goo","matches":[]})");
  EXPECT_EQ(ResultPosts(), 0);
}

TEST_F(AddressPanelUiTest, AForgottenWindowOwesNoPanel) {
  host_.Overlay().SetContentArea(kShell, {0, 0, 0, 0});
  panel_.OpenForEmptiedWindow(kShell);
  CloseWindow();
  host_.presented[kShell] = kBrowser;
  EXPECT_FALSE(panel_.TakeOwedPanel(kShell));
}

TEST_F(AddressPanelUiTest, ALateFocusTaskOfAGoneWindowDoesNothing) {
  OpenUnderTheBar();
  Submit("example.com");
  ASSERT_EQ(host_.tasks.size(), 1U);
  CloseWindow();
  host_.RunTasks();
  EXPECT_TRUE(host_.focused_content.empty());
}

TEST_F(AddressPanelUiTest, TheOwedNewTabPanelOpensOnce) {
  host_.Overlay().SetContentArea(kShell, {0, 0, 0, 0});
  panel_.OpenForEmptiedWindow(kShell);
  EXPECT_FALSE(panel_.IsOpen(kShell));
  EXPECT_TRUE(panel_.TakeOwedPanel(kShell));
  EXPECT_FALSE(panel_.TakeOwedPanel(kShell));

  host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
  panel_.OpenForEmptiedWindow(kShell);
  ASSERT_TRUE(panel_.IsOpen(kShell));
  EXPECT_FALSE(panel_.TakeOwedPanel(kShell));
  // A panel for a new tab: the text opens in a new tab.
  Submit("example.com");
  EXPECT_EQ(
      host_.commands.calls,
      (std::vector<std::string>{"new_tab " + B(kBrowser) + " 'about:blank'"}));
}

// Settings, Advanced: a row a panel for a new tab opens is a new tab the
// user asked for; the host is given the tabs from before the call, which tell
// that tab ("Open new tabs"). A row into the current tab is not.
TEST_F(AddressPanelUiTest, ARowIntoANewTabIsHandedOnForPlacement) {
  TabItem one;
  one.id = 1;
  one.active = true;
  host_.raw_tabs[kShell] = {one};
  host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
  panel_.OpenForNewTab(kShell);
  Query("goo");
  Pick(0);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) +
                                  " 0 new_foreground"),
            1);
  EXPECT_EQ(host_.placed_since, std::vector<std::string>{B(kBrowser) + " 1"});

  host_.placed_since.clear();
  OpenUnderTheBar();
  Query("goo");
  Pick(0, /*id=*/2);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) + " 0 current"),
            1);
  EXPECT_TRUE(host_.placed_since.empty());
}

TEST_F(AddressPanelUiTest, AnOpenPanelIsNotOwedAgain) {
  OpenUnderTheBar();
  host_.Overlay().SetContentArea(kShell, {0, 0, 0, 0});
  panel_.OpenForEmptiedWindow(kShell);
  EXPECT_FALSE(panel_.TakeOwedPanel(kShell));
}

TEST_F(AddressPanelUiTest, CtrlLFocusesTheBarOnlyForThePresentedBrowser) {
  panel_.FocusAddressBar(kShell, kOther);
  panel_.FocusAddressBar(kShell, 0);
  EXPECT_TRUE(host_.focused.empty());
  EXPECT_TRUE(host_.page_posts.empty());
  panel_.FocusAddressBar(kShell, kBrowser);
  EXPECT_EQ(host_.focused, (std::vector<ShellId>{kShell}));
  EXPECT_EQ(host_.page_posts,
            (std::vector<std::string>{std::to_string(kShell) + " " +
                                      MakeFocusAddressBarMessage()}));
}

// Mac OmniBoxViewModel.swift:425-433: over a group's overview the panel
// opens empty, whatever the bar shows.
TEST_F(AddressPanelUiTest, OverAnOverviewThePanelOpensEmpty) {
  host_.overview_groups[kShell] = "g1";
  PageAction request;
  request.kind = PageActionKind::kAddressPanel;
  request.text = "example.com/behind";
  request.width = 460;
  panel_.Open(kShell, request);
  ASSERT_TRUE(panel_.IsOpen(kShell));
  for (const auto& post : port_.posts) {
    EXPECT_EQ(post.json.find("example.com/behind"), std::string::npos);
  }
}

// OmniBoxViewModel.swift:708-712: the submission is a new tab, the group's
// first member; the tab behind the overview is not navigated.
TEST_F(AddressPanelUiTest, OverAnOverviewTheTextOpensTheGroupsFirstTab) {
  host_.overview_groups[kShell] = "g1";
  OpenUnderTheBar();
  Submit("example.com");
  EXPECT_EQ(host_.tabs.calls, (std::vector<std::string>{
                                  "open " + B(kBrowser) + " about:blank",
                                  "navigate " + B(kBrowser) + " example.com"}));
  EXPECT_EQ(host_.group_calls,
            (std::vector<std::string>{
                "close_overview " + std::to_string(kShell),
                "first_in_group " + B(kBrowser) + " g1 " +
                    std::to_string(host_.tabs.next_opened - 1)}));
}

// The new-tab panel (Ctrl+T under Omnibox) takes the same way
// (Actions.swift:13-35, OmniBoxViewModel.swift:95-97).
TEST_F(AddressPanelUiTest, OverAnOverviewTheNewTabPanelOpensTheGroupsTab) {
  host_.overview_groups[kShell] = "g1";
  panel_.OpenForNewTab(kShell);
  Submit("example.com");
  ASSERT_EQ(host_.group_calls.size(), 2u);
  EXPECT_EQ(host_.group_calls[1].rfind("first_in_group", 0), 0u);
  EXPECT_TRUE(host_.commands.calls.empty());
}

// OmniBoxViewModel.swift:603-607: a chosen suggestion goes the same way,
// also one that asks to switch to its open tab.
TEST_F(AddressPanelUiTest, OverAnOverviewAPickedRowOpensTheGroupsFirstTab) {
  host_.overview_groups[kShell] = "g1";
  host_.raw_tabs[kShell] = {};
  TabItem opened;
  opened.id = 55;
  host_.tabs.omnibox_opens = opened;
  OpenUnderTheBar();
  Query("goo");
  host_.tabs.calls.clear();
  Answer(R"(,"text":"goo","line":1,"switch_tab":true)");
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) +
                                  " 1 new_foreground"),
            1);
  ASSERT_EQ(host_.group_calls.size(), 2u);
  EXPECT_EQ(host_.group_calls[1], "first_in_group " + B(kBrowser) + " g1 55");
}

// An incognito window (or an Incognito Space): Chromium opens some of its own
// pages only in a window of the original profile. A new tab asked for with
// such an address, in any of its usual spellings, is opened at that address,
// which Chromium sends there: no blank tab is made first, which would stay
// behind.
TEST_F(AddressPanelUiTest, OffTheRecordABrowserPageLeavesNoBlankTab) {
  host_.keeps_no_data.insert(kShell);
  const std::pair<const char*, const char*> kTyped[] = {
      {"chrome://history", "chrome://history"},
      {" Chrome://settings/privacy?a=b#c ", "chrome://settings/privacy?a=b#c"},
      {"chrome:history", "chrome://history"},
      {"phi://settings", "chrome://settings"},
      {"PHI://settings", "chrome://settings"},
      {"about:settings", "chrome://settings"},
      {"about://password-manager/x y", "chrome://password-manager/x y"},
      {"view-source:chrome://settings", "view-source:chrome://settings"},
  };
  int id = 0;
  for (const auto& [typed, opened] : kTyped) {
    SCOPED_TRACE(typed);
    host_.commands.calls.clear();
    host_.tabs.calls.clear();
    panel_.OpenForNewTab(kShell);
    Answer(std::string(R"(,"text":")") + typed + R"(")", ++id);
    EXPECT_EQ(host_.commands.calls,
              (std::vector<std::string>{"new_tab " + B(kBrowser) + " '" +
                                        opened + "'"}));
    EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  }
}

// Everything else typed there opens as before: a new tab of that window in
// which the framework reads the text. A text that only looks like a browser
// page (a search, a host with a port, the blank page) is the framework's to
// read.
TEST_F(AddressPanelUiTest, OffTheRecordOtherTextStillOpensInTheNewTab) {
  host_.keeps_no_data.insert(kShell);
  int id = 0;
  for (const char* typed :
       {"example.com", "two words", "https://example.com/", "about: me",
        "chrome://two words", "chrome://", "chrome:80", "about:blank",
        "about:srcdoc", "About:Blank#x", "chrome", "file:///tmp/x",
        "view-source:https://example.com/", "view-source:"}) {
    SCOPED_TRACE(typed);
    host_.commands.calls.clear();
    host_.tabs.calls.clear();
    panel_.OpenForNewTab(kShell);
    Answer(std::string(R"(,"text":")") + typed + R"(")", ++id);
    EXPECT_EQ(host_.commands.calls,
              (std::vector<std::string>{"new_tab " + B(kBrowser) +
                                        " 'about:blank'"}));
    EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kBrowser) + " " + typed),
              1);
  }
}

// A window that keeps profile data shows every page itself: unchanged.
TEST_F(AddressPanelUiTest, InANormalWindowABrowserPageOpensAsAnyText) {
  panel_.OpenForNewTab(kShell);
  Submit("phi://settings");
  EXPECT_EQ(
      host_.commands.calls,
      (std::vector<std::string>{"new_tab " + B(kBrowser) + " 'about:blank'"}));
  EXPECT_EQ(
      host_.tabs.CountCalls("navigate " + B(kBrowser) + " chrome://settings"),
      1);
}

// Over a group's overview: the page opened in another window is no member of
// the group, and nothing blank joins it; one that stays in the window is its
// first member, as any other text's tab.
TEST_F(AddressPanelUiTest, OffTheRecordABrowserPageOverAnOverview) {
  host_.keeps_no_data.insert(kShell);
  host_.overview_groups[kShell] = "g1";
  TabItem one;
  one.id = 1;
  one.active = true;
  host_.raw_tabs[kShell] = {one};
  host_.tabs.windows[kBrowser].items = {one};
  OpenUnderTheBar();
  Submit("chrome://history");
  EXPECT_EQ(host_.tabs.CountCalls("open " + B(kBrowser) + " chrome://history"),
            1);
  EXPECT_EQ(host_.tabs.CountCalls("open"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_EQ(
      host_.group_calls,
      (std::vector<std::string>{"close_overview " + std::to_string(kShell)}));

  // No tab could be opened: nothing joins the group either.
  host_.overview_groups[kShell] = "g1";
  host_.group_calls.clear();
  host_.tabs.opens_succeed = false;
  OpenUnderTheBar();
  Answer(R"(,"text":"chrome://version")", /*id=*/2);
  EXPECT_EQ(host_.group_calls.size(), 1u);
  host_.tabs.opens_succeed = true;

  host_.overview_groups[kShell] = "g1";
  host_.group_calls.clear();
  host_.tabs.on_call = [this](const std::string& call) {
    if (call == "open " + B(kBrowser) + " chrome://version") {
      TabItem opened;
      opened.id = host_.tabs.next_opened;
      opened.active = true;
      std::vector<TabItem>& items = host_.tabs.windows[kBrowser].items;
      items[0].active = false;
      items.push_back(opened);
    }
  };
  const int32_t version = host_.tabs.next_opened;
  OpenUnderTheBar();
  Answer(R"(,"text":"chrome://version")", /*id=*/3);
  ASSERT_EQ(host_.group_calls.size(), 2u);
  EXPECT_EQ(host_.group_calls[1],
            "first_in_group " + B(kBrowser) + " g1 " + std::to_string(version));
}

// A panel closed without a submission, or an empty one, leaves the overview;
// the keyboard stays with the overlay that shows it, not the page behind.
TEST_F(AddressPanelUiTest, ClosingThePanelLeavesTheOverviewAndItsKeyboard) {
  host_.overview_groups[kShell] = "g1";
  OpenUnderTheBar();
  Submit("   ");
  host_.RunTasks();
  EXPECT_TRUE(host_.tabs.calls.empty());
  EXPECT_TRUE(host_.group_calls.empty());
  EXPECT_TRUE(host_.focused_content.empty());
}

// OmniBoxViewModel.swift:95-97 and createTabInCurrentOverviewGroup: a panel
// opened over an overview that is gone at the submission does nothing.
TEST_F(AddressPanelUiTest, TheOverviewGoneBeforeTheSubmissionDropsIt) {
  host_.overview_groups[kShell] = "g1";
  OpenUnderTheBar();
  host_.overview_groups.clear();
  Submit("example.com");
  EXPECT_TRUE(host_.tabs.calls.empty());
  EXPECT_TRUE(host_.group_calls.empty());
}

// The agent's lock: as the header menu's "New Tab in Group" (agent_lock.cc).
TEST_F(AddressPanelUiTest, UnderTheAgentsLockNoTabIsOpenedInTheGroup) {
  host_.overview_groups[kShell] = "g1";
  OpenUnderTheBar();
  host_.agent_locked.insert(kShell);
  Submit("example.com");
  EXPECT_TRUE(host_.tabs.calls.empty());
  EXPECT_TRUE(host_.group_calls.empty());
}

// Clearing the overview calls out; a window that presents another
// Browser by then gets no tab.
TEST_F(AddressPanelUiTest, AnotherBrowserAfterTheClearOpensNothing) {
  host_.overview_groups[kShell] = "g1";
  OpenUnderTheBar();
  host_.on_close_overview = [this] { host_.presented[kShell] = kOther; };
  Submit("example.com");
  EXPECT_TRUE(host_.tabs.calls.empty());
  EXPECT_EQ(host_.group_calls.size(), 1u);
}

// Reader View (Mac OmniBoxViewModel.swift:767 in navigateCurrentTab,
// BrowserState.swift:5197-5208): typed text into the current tab closes its
// Reader before the navigation, which goes to the origin tab (the Browser's
// active tab), never to the reader page.
TEST_F(AddressPanelUiTest, TypedTextClosesTheCurrentTabsReaderFirst) {
  OpenUnderTheBar();
  host_.tabs.calls.clear();
  Submit("127.0.0.1/next.html");
  EXPECT_EQ(host_.reader_closes,
            (std::vector<std::string>{std::to_string(kShell) + " 0"}));
  EXPECT_EQ(host_.tabs.calls,
            (std::vector<std::string>{"navigate " + B(kBrowser) +
                                      " 127.0.0.1/next.html"}));
}

// OmniBoxViewModel.swift:657: a suggestion into the current tab too.
TEST_F(AddressPanelUiTest, ARowIntoTheCurrentTabClosesItsReaderFirst) {
  OpenUnderTheBar();
  Query("goo");
  host_.tabs.calls.clear();
  Pick(0);
  EXPECT_EQ(host_.reader_closes,
            (std::vector<std::string>{std::to_string(kShell) + " 0"}));
  ASSERT_FALSE(host_.tabs.calls.empty());
  EXPECT_EQ(host_.tabs.calls[0], "omnibox_open " + B(kBrowser) + " 0 current");
}

// What Mac's two call sites do not reach stays as today: a submission into
// a new tab (a panel for a new tab, a bound tab), a row that switches to
// its open tab, empty text (OmniBoxViewModel.swift:483-506 returns before).
TEST_F(AddressPanelUiTest, SubmissionsThatOpenNoPageInTheTabKeepItsReader) {
  host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
  panel_.OpenForNewTab(kShell);
  Submit("example.com");
  panel_.OpenForNewTab(kShell);
  Query("goo");
  Pick(0, /*id=*/2);
  OpenUnderTheBar();
  Query("goo");
  Answer(R"(,"text":"goo","line":1,"switch_tab":true)", /*id=*/3);
  OpenUnderTheBar();
  Submit("  ");
  TabItem bound;
  bound.id = 1;
  bound.active = true;
  bound.tag = "pinned-guid";
  host_.raw_tabs[kShell] = {bound};
  OpenUnderTheBar();
  Submit("example.com");
  EXPECT_TRUE(host_.reader_closes.empty());
}

// Closing the reader may call back: a window that presents
// another Browser by then is not navigated.
TEST_F(AddressPanelUiTest, ACallBackOfTheReaderCloseStopsTheNavigation) {
  host_.on_close_reader = [this] { host_.presented[kShell] = kOther; };
  OpenUnderTheBar();
  host_.tabs.calls.clear();
  Submit("example.com");
  EXPECT_EQ(host_.reader_closes.size(), 1u);
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kBrowser) + " example.com"),
            0);
  host_.presented[kShell] = kBrowser;
  OpenUnderTheBar();
  Query("goo");
  host_.presented[kShell] = kBrowser;
  host_.tabs.calls.clear();
  Pick(0, /*id=*/2);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) + " 0 current"),
            0);
}

// Mac OmniBoxViewModel.swift:770-784 (navigateCurrentTab on the
// presented peek): opened with a Peek shown, typed text navigates that Peek
// in place; the opener is not navigated and its Reader is not closed.
TEST_F(AddressPanelUiTest, TypedTextOverAShownPeekNavigatesThePeek) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Submit("example.com/next");
  EXPECT_EQ(host_.tabs.calls, (std::vector<std::string>{"navigate " + B(kPeek) +
                                                        " example.com/next"}));
  EXPECT_TRUE(host_.reader_closes.empty());
  EXPECT_TRUE(host_.commands.calls.empty());
  EXPECT_TRUE(PostedClosed());
  // The keyboard goes back as after any submission (the controller gives it
  // to the shown Peek).
  host_.RunTasks();
  EXPECT_EQ(host_.focused_content, (std::vector<ShellId>{kShell}));
}

// Mac OmniBoxViewModel.swift:391-401, BrowserState.swift:4300-4304: a
// bound opener (a pinned tab) does not open the Peek's submission in a new
// tab: the Peek is asked, and it is never bound (with the Peek
// hidden a bound tab still opens a new tab).
TEST_F(AddressPanelUiTest, OverAPeekABoundOpenerOpensNoNewTab) {
  TabItem bound;
  bound.id = 1;
  bound.active = true;
  bound.tag = "pinned-guid";
  host_.raw_tabs[kShell] = {bound};
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Submit("example.com");
  EXPECT_EQ(host_.tabs.calls, (std::vector<std::string>{"navigate " + B(kPeek) +
                                                        " example.com"}));
  EXPECT_TRUE(host_.commands.calls.empty());

  host_.shown_peek.erase(kShell);
  host_.tabs.calls.clear();
  OpenUnderTheBar();
  Answer(R"(,"text":"example.com")", /*id=*/2);
  EXPECT_EQ(
      host_.commands.calls,
      (std::vector<std::string>{"new_tab " + B(kBrowser) + " 'about:blank'"}));
}

// Mac OmniBoxViewModel.swift:641-658: a picked suggestion over a Peek
// navigates the Peek to the row's url, read from the result set the panel
// holds; a row with no url navigates to the typed text. Never Chromium's
// own open of the line, which would load in the opener.
TEST_F(AddressPanelUiTest, APickedRowOverAPeekNavigatesThePeekToItsUrl) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Query("goo");
  panel_.OnOmniboxResults(
      kBrowser,
      R"({"input":"goo","matches":[{"line":0,"type":"search-what-you-typed",)"
      R"("url":"https://engine/?q=goo"},{"line":1,"type":"history-url",)"
      R"("url":"http://localhost:8/pcard?name=a"},{"line":2,"type":"x",)"
      R"("url":""}]})");
  host_.tabs.calls.clear();
  Pick(1);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kPeek) +
                                  " http://localhost:8/pcard?name=a"),
            1);
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kBrowser)), 0);
  EXPECT_TRUE(host_.reader_closes.empty());

  OpenUnderTheBar();
  Query("goo");
  panel_.OnOmniboxResults(kBrowser,
                          R"({"input":"goo","matches":[{"line":0,"url":""}]})");
  host_.tabs.calls.clear();
  Pick(0, /*id=*/2);
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kPeek) + " goo"), 1);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
}

// A row whose line the held set does not have (none came yet) opens
// nothing anywhere.
TEST_F(AddressPanelUiTest, APickedRowOverAPeekWithoutItsSetOpensNothing) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Query("goo");
  host_.tabs.calls.clear();
  Pick(3);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
}

// Ctrl on a row whose page is open keeps today's path (switch to the
// tab); an engine chip's search navigates the Peek as typed text does.
TEST_F(AddressPanelUiTest, OverAPeekSwitchRowsStayAndEngineSearchesGoToIt) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Query("goo");
  Answer(R"(,"text":"goo","line":1,"switch_tab":true)");
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open " + B(kBrowser) + " 1 switch"),
            1);
  host_.tabs.keyword_urls["k|q"] = "https://engine/?q=q";
  OpenUnderTheBar();
  host_.tabs.calls.clear();
  Answer(R"(,"text":"q","keyword":"k")", /*id=*/2);
  EXPECT_EQ(host_.tabs.calls,
            (std::vector<std::string>{
                "keyword_url " + B(kBrowser) + " k 'q'",
                "navigate " + B(kPeek) + " https://engine/?q=q"}));
}

// A panel opened for a new tab is not aimed at the shown Peek.
TEST_F(AddressPanelUiTest, TheNewTabPanelIsNotAimedAtThePeek) {
  host_.shown_peek[kShell] = kPeek;
  panel_.OpenForNewTab(kShell);
  Submit("example.com");
  EXPECT_EQ(
      host_.commands.calls,
      (std::vector<std::string>{"new_tab " + B(kBrowser) + " 'about:blank'"}));
  EXPECT_EQ(host_.tabs.CountCalls("navigate " + B(kPeek)), 0);
}

// Mac OmniBoxViewModel.swift:770-779: the Peek went before the
// submission arrived: dropped, nothing navigated or opened anywhere; the
// panel still ends.
TEST_F(AddressPanelUiTest, ASubmissionForAPeekThatWentIsDropped) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Query("goo");
  host_.shown_peek.erase(kShell);
  host_.tabs.calls.clear();
  Submit("example.com");
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
  EXPECT_TRUE(host_.commands.calls.empty());
  EXPECT_TRUE(host_.reader_closes.empty());
  EXPECT_TRUE(PostedClosed());
}

// A second Peek in its place: a late result for the first goes to
// neither, nor to the opener.
TEST_F(AddressPanelUiTest, AResultForAReplacedPeekGoesNowhere) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  Query("goo");
  panel_.OnOmniboxResults(
      kBrowser, R"({"input":"goo","matches":[{"line":0,"url":"https://a/"}]})");
  host_.shown_peek[kShell] = kPeek2;
  host_.tabs.calls.clear();
  Pick(0);
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_EQ(host_.tabs.CountCalls("omnibox_open"), 0);
}

// Point 4 (Mac OmniBoxViewModel.swift:330-347): the panel's Peek closed or
// replaced: the panel closes. The same Peek still shown, or a panel opened
// with no Peek (another Peek comes up), stays open (OPT:255, :273).
TEST_F(AddressPanelUiTest, ThePanelClosesWhenItsPeekGoes) {
  OpenUnderTheBar();
  host_.shown_peek[kShell] = kPeek;
  panel_.OnShownPeekChanged(kShell);
  EXPECT_TRUE(panel_.IsOpen(kShell)) << "not opened over a Peek";
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  ASSERT_FALSE(panel_.IsOpen(kShell));

  OpenUnderTheBar();
  panel_.OnShownPeekChanged(kShell);
  EXPECT_TRUE(panel_.IsOpen(kShell)) << "its Peek still shown";
  host_.shown_peek[kShell] = kPeek2;
  panel_.OnShownPeekChanged(kShell);
  EXPECT_FALSE(panel_.IsOpen(kShell));
  EXPECT_TRUE(PostedClosed());
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);

  OpenUnderTheBar();
  host_.shown_peek.erase(kShell);
  panel_.OnShownPeekChanged(kShell);
  EXPECT_FALSE(panel_.IsOpen(kShell));
}

// The opener closes with the panel open over its Peek (the window
// presents another Browser, the Peek went): the panel closes, nothing
// navigates.
TEST_F(AddressPanelUiTest, TheOpenerClosingUnderThePanelNavigatesNothing) {
  host_.shown_peek[kShell] = kPeek;
  OpenUnderTheBar();
  host_.presented[kShell] = kOther;
  host_.shown_peek.erase(kShell);
  panel_.OnShownPeekChanged(kShell);
  EXPECT_FALSE(panel_.IsOpen(kShell));
  host_.RunTasks();
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
  EXPECT_TRUE(host_.commands.calls.empty());
}

// The engine's call calls back and the Peek goes
// inside it: nothing is navigated.
TEST_F(AddressPanelUiTest, APeekGoneDuringTheEnginesCallIsNotNavigated) {
  host_.shown_peek[kShell] = kPeek;
  host_.tabs.keyword_urls["k|q"] = "https://engine/?q=q";
  OpenUnderTheBar();
  host_.tabs.on_call = [this](const std::string& call) {
    if (call.rfind("keyword_url", 0) == 0) {
      host_.shown_peek.erase(kShell);
    }
  };
  Answer(R"(,"text":"q","keyword":"k")");
  EXPECT_EQ(host_.tabs.CountCalls("navigate"), 0);
}

}  // namespace
}  // namespace phi_client
