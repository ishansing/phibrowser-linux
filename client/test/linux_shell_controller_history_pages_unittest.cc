// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The History tabs' page panels in the shell controller: a tab at
// chrome://history shows the History page over its pane (Mac
// WebContentViewController.swift:1711-1791, :1964-2001), shown again after
// every change of what the window shows (shell header rule 58: the
// framework never shows a page panel again by itself), given the keyboard
// where the controller gives the page the keyboard (Mac :768-785), and named
// "History" in the tab list (Mac Tab.swift:531-538). Each panel's page is
// connected to the history of its Browser's profile (HistoryPages; Mac
// NativeHistoryViewController.swift:30-44). Driven through the controller's
// public interface with the fake shell host and a fake history backend.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/archive_pages.h"
#include "client/archive_restore.h"
#include "client/client_delegate.h"
#include "client/linux_shell_controller.h"
#include "client/png_encode.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_history_backend.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "client/test/message_list.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int64_t kBrowser = 100;
constexpr int64_t kIncognito = 300;
constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr char kHistory[] = "chrome://history/";
constexpr char kQuery[] =
    R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
    R"("keyword":"","host":"","begin":0,"end":1700086400,)"
    R"("cursor":"","limit":150}})";
constexpr char kPayload[] = R"({"nextCursor":"","visits":[]})";
constexpr char kProfileMessage[] = R"({"v":1,"type":"history_profile"})";
constexpr char kReplyMessage[] =
    R"({"v":1,"type":"history_reply","id":7,"status":0,)"
    R"("result":{"nextCursor":"","visits":[]}})";
constexpr char kChangedMessage[] =
    R"({"v":1,"type":"history_changed","deleted":false})";

// The page's panel, which names it in its icon paths.
std::string Icons(int32_t panel) {
  return R"({"v":1,"type":"history_icons","panel":)" + std::to_string(panel) +
         "}";
}

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

// Tabs 1-3 of ThreeTabs with tab 1 at chrome://history and `active` the
// active one.
TabsSnapshot HistoryFirst(int32_t active = 1) {
  TabsSnapshot snapshot = ThreeTabs();
  snapshot.items[0].url = kHistory;
  snapshot.items[0].visible_url = kHistory;
  snapshot.items[0].title = "History - Chromium";
  for (TabItem& item : snapshot.items) {
    item.active = item.id == active;
  }
  return snapshot;
}

// `snapshot` with tabs `a` and `b` (ids 1-3) in one split.
TabsSnapshot Split(TabsSnapshot snapshot, int32_t a, int32_t b) {
  snapshot.items[a - 1].split_id = "sp";
  snapshot.items[b - 1].split_id = "sp";
  TabSplit pair;
  pair.id = "sp";
  pair.tabs = {a, b};
  snapshot.splits = {pair};
  return snapshot;
}

class HistoryPagesControllerTest : public testing::Test {
 protected:
  HistoryPagesControllerTest() : controller_(&host_, &NoResource, 10, 10) {
    // Page panels made and shown as shell header rule 58 says.
    host_.next_page_panel = 1;
    host_.show_page_panel_by_rule = true;
    // Every panel's page counts as ready for PostToPagePanel.
    host_.page_panel_ready = true;
    source_.spaces = {StyledSpace("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetHistoryBackend(&history_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space (of `profile`) with Browser 100
  // holding `tabs`.
  ShellId Start(const TabsSnapshot& tabs = HistoryFirst(),
                const char* profile = "Default") {
    source_.spaces[0].profile_id = profile;
    tabs_.windows[kBrowser] = tabs;
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell_);
    framework_.ChromiumBrowser(kBrowser, profile);
    host_.RunTasks();
    return shell_;
  }
  // A second window on Space s2 of `profile` (which must be listed before
  // Start), its Browser 200 holding HistoryFirst with the tab ids 11-13.
  ShellId SecondWindow(const char* profile) {
    TabsSnapshot tabs = HistoryFirst();
    for (TabItem& item : tabs.items) {
      item.id += 10;
    }
    tabs_.windows[200] = tabs;
    const ShellId second = framework_.ChromiumBrowser(200, profile);
    host_.RunTasks();
    controller_.OnOverlayReady(second);
    host_.RunTasks();
    return second;
  }
  void Ready(ShellId shell, int32_t panel) {
    controller_.OnPagePanelReady(shell, panel);
    host_.RunTasks();
  }
  void Ask(ShellId shell, int32_t panel) {
    controller_.OnPagePanelMessage(shell, panel, kQuery);
    host_.RunTasks();
  }
  void Reply(int64_t request) {
    controller_.OnHistoryReply(request, 0, kPayload);
    host_.RunTasks();
  }
  // What was posted to page panel `panel` of `shell`.
  std::vector<std::string> Posted(ShellId shell, int32_t panel) const {
    const std::string prefix = "post-page:" + std::to_string(shell) + ":" +
                               std::to_string(panel) + ":";
    std::vector<std::string> posted;
    for (const std::string& line : host_.panel_log) {
      if (line.rfind(prefix, 0) == 0) {
        posted.push_back(line.substr(prefix.size()));
      }
    }
    return posted;
  }
  void Change(int64_t window, const TabsSnapshot& snapshot) {
    tabs_.windows[window] = snapshot;
    ViewOf view(window, snapshot);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
    host_.RunTasks();
  }
  // A change of `window` with `reason` and its tabs as they are.
  void Notice(int64_t window, WindowChangeReason reason) {
    ViewOf view(window, tabs_.windows[window]);
    controller_.OnWindowChanged(view.view, reason);
    host_.RunTasks();
  }
  // The client resource `path` ("" when not found).
  std::string Fetch(const std::string& path, bool* found) {
    CollectingSink sink;
    *found = true;  // The controller must set it either way.
    controller_.GetShellResource(path.c_str(), &sink, found);
    return sink.text;
  }
  void Page(const std::string& json) {
    controller_.OnShellPageMessage(shell_, json.c_str());
    host_.RunTasks();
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
  // The last tabs slice posted to the shell page.
  std::string LastTabs() const {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::string& json = host_.posts[i].json;
      const size_t at = json.find("\"tabs\":{");
      if (host_.posts[i].shell == shell_ && at != std::string::npos) {
        return json.substr(at);
      }
    }
    return "";
  }
  using Log = std::vector<std::string>;

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  FakeHistoryBackend history_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// Mac :1990-2001: the focused tab on the route, alone: its page over it.
TEST_F(HistoryPagesControllerTest, AHistoryTabShownAloneGetsItsPanel) {
  Start();
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

// The address typed into a tab that is shown: the snapshot of the change.
TEST_F(HistoryPagesControllerTest, NavigatingTheShownTabToHistoryShowsIt) {
  Start(ThreeTabs());
  EXPECT_TRUE(host_.page_panel_log.empty());
  Change(kBrowser, HistoryFirst());
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

// Mac :1928-1931: an incognito Phi window shows no page.
TEST_F(HistoryPagesControllerTest, AnIncognitoWindowShowsNoPanel) {
  Start(ThreeTabs());
  tabs_.windows[kIncognito] = HistoryFirst();
  const ShellId incognito = framework_.IncognitoBrowser(kIncognito);
  host_.RunTasks();
  controller_.OnOverlayReady(incognito);
  Change(kIncognito, HistoryFirst());
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Shell header rule 58 (the framework hides, never shows again) and Mac
// :625-628.
TEST_F(HistoryPagesControllerTest, ATabSwitchAwayAndBackShowsItAgain) {
  Start();
  host_.page_panel_log.clear();
  Change(kBrowser, HistoryFirst(2));
  EXPECT_TRUE(host_.page_panel_log.empty());
  Change(kBrowser, HistoryFirst(1));
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
  // Later snapshots of the same screen call nothing.
  Change(kBrowser, HistoryFirst(1));
  EXPECT_EQ(host_.page_panel_log.size(), 1u);
}

// A Space switch away and back (Ctrl+2, Ctrl+1): the same panel shown
// again, and the keyboard the switch gives the page goes to it (Mac
// :768-785; the switch's FocusContent).
TEST_F(HistoryPagesControllerTest, ASpaceSwitchAwayAndBackShowsItAgain) {
  source_.spaces.push_back(StyledSpace("s2"));
  Start();
  host_.page_panel_log.clear();
  bool handled = false;
  controller_.OnShellKey(shell_, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  host_.RunTasks();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell_], 200);
  EXPECT_TRUE(host_.page_panel_log.empty());
  controller_.OnShellKey(shell_, 200, 0x31, kCtrl, &handled);  // Ctrl+1.
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell_], kBrowser);
  EXPECT_EQ(host_.page_panel_log,
            (Log{Show(1, kBrowser, 1), "focus:" + S() + ":1"}));
}

// Mac :1975-1987: a split of the History tab and another: one panel, over
// the History tab; the split dissolved: shown again.
TEST_F(HistoryPagesControllerTest, ASplitShowsItOverTheHistoryPane) {
  Start(HistoryFirst(2));
  EXPECT_TRUE(host_.page_panel_log.empty());
  Change(kBrowser, Split(HistoryFirst(2), 1, 2));
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1, /*focus=*/false)}));
  host_.page_panel_log.clear();
  Change(kBrowser, HistoryFirst(1));
  EXPECT_EQ(host_.page_panel_log, (Log{Show(1, kBrowser, 1)}));
}

// Mac :1727-1730, :2056-2066: the tab leaves the route: its panel goes;
// Back to it: a new panel.
TEST_F(HistoryPagesControllerTest, LeavingTheRouteDestroysThePanel) {
  Start();
  host_.page_panel_log.clear();
  TabsSnapshot left = HistoryFirst();
  left.items[0].url = "http://127.0.0.1:8000/a.html";
  left.items[0].visible_url = left.items[0].url;
  Change(kBrowser, left);
  EXPECT_EQ(host_.page_panel_log, (Log{"destroy:" + S() + ":1"}));
  host_.page_panel_log.clear();
  Change(kBrowser, HistoryFirst());
  EXPECT_EQ(host_.page_panel_log, (Log{Create(2), Show(2, kBrowser, 1)}));
}

// The route follows the committed address: while a page typed into the
// History tab is loading (only the visible address has moved), the History
// page stays over the tab; it goes when the new page commits.
TEST_F(HistoryPagesControllerTest,
       ALoadLeavingTheRouteKeepsThePanelTillCommit) {
  Start();
  host_.page_panel_log.clear();
  TabsSnapshot loading = HistoryFirst();
  loading.items[0].visible_url = "http://127.0.0.1:8000/slow.html";
  Change(kBrowser, loading);
  EXPECT_TRUE(host_.page_panel_log.empty());
  TabsSnapshot committed = loading;
  committed.items[0].url = committed.items[0].visible_url;
  Change(kBrowser, committed);
  EXPECT_EQ(host_.page_panel_log, (Log{"destroy:" + S() + ":1"}));
}

// The other way: chrome://history typed into a tab gets its page when the
// address commits, not while it is only the pending one.
TEST_F(HistoryPagesControllerTest, AnAddressToHistoryShowsThePageAtCommit) {
  Start(ThreeTabs());
  TabsSnapshot loading = ThreeTabs();
  loading.items[0].visible_url = kHistory;
  Change(kBrowser, loading);
  EXPECT_TRUE(host_.page_panel_log.empty());
  Change(kBrowser, HistoryFirst());
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, kBrowser, 1)}));
}

// A Browser the window does not present follows the committed address too.
TEST_F(HistoryPagesControllerTest, AHiddenSpacesLoadKeepsThePanelTillCommit) {
  source_.spaces.push_back(StyledSpace("s2"));
  Start();
  bool handled = false;
  controller_.OnShellKey(shell_, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  host_.RunTasks();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell_], 200);
  host_.page_panel_log.clear();
  TabsSnapshot loading = HistoryFirst();
  loading.items[0].visible_url = "http://127.0.0.1:8000/slow.html";
  Change(kBrowser, loading);
  EXPECT_TRUE(host_.page_panel_log.empty());
  TabsSnapshot committed = loading;
  committed.items[0].url = committed.items[0].visible_url;
  Change(kBrowser, committed);
  EXPECT_EQ(host_.page_panel_log, (Log{"destroy:" + S() + ":1"}));
}

// The tab closes: its panel goes.
TEST_F(HistoryPagesControllerTest, TheTabClosingDestroysThePanel) {
  Start();
  host_.page_panel_log.clear();
  TabsSnapshot two = HistoryFirst();
  two.items.erase(two.items.begin());
  two.items[0].active = true;
  Change(kBrowser, two);
  EXPECT_EQ(host_.page_panel_log, (Log{"destroy:" + S() + ":1"}));
}

// Shell header rule 58: the framework destroys the shell's panels with it: no
// call with the dead shell afterwards.
TEST_F(HistoryPagesControllerTest, TheShellClosingCallsNothingAfter) {
  Start();
  host_.dead.insert(shell_);
  controller_.OnShellClosed(shell_);
  controller_.OnBrowserWindowClosing(kBrowser);
  host_.RunTasks();
  EXPECT_EQ(host_.dead_id_calls, 0);
}

// Mac focusWebContent (:775-785): focus_content gives the page the keyboard
// and then the focused tab's History page.
TEST_F(HistoryPagesControllerTest, FocusContentGivesThePanelTheKeyboard) {
  Start();
  host_.focus_log.clear();
  host_.page_panel_log.clear();
  Page("{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (Log{"instance"}));
  EXPECT_EQ(host_.page_panel_log, (Log{"focus:" + S() + ":1"}));
}

// Mac :776-781: the panel over the other pane of the split does not take
// it when the focused tab is not on the route.
TEST_F(HistoryPagesControllerTest, FocusContentLeavesTheOtherPanesPanel) {
  Start(HistoryFirst(2));
  Change(kBrowser, Split(HistoryFirst(2), 1, 2));
  host_.focus_log.clear();
  host_.page_panel_log.clear();
  Page("{\"v\":1,\"type\":\"focus_content\"}");
  EXPECT_EQ(host_.focus_log, (Log{"instance"}));
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// Mac Tab.swift:531-538: the tab list names the History tab "History".
TEST_F(HistoryPagesControllerTest, TheTabListNamesItHistory) {
  Start();
  const std::string tabs = LastTabs();
  EXPECT_NE(tabs.find("\"title\":\"History\""), std::string::npos) << tabs;
  EXPECT_EQ(tabs.find("History - Chromium"), std::string::npos) << tabs;
  EXPECT_NE(tabs.find("\"title\":\"T2\""), std::string::npos) << tabs;
}

// Shell header rule 58's callbacks for a panel nobody made, or a dead shell:
// nothing.
TEST_F(HistoryPagesControllerTest, ReadyOrMessageOfAnUnknownPanelDoNothing) {
  Start();
  host_.page_panel_log.clear();
  host_.posts.clear();
  controller_.OnPagePanelReady(shell_, 99);
  controller_.OnPagePanelMessage(shell_, 99, "{\"v\":1,\"type\":\"x\"}");
  controller_.OnPagePanelReady(shell_ + 50, 1);
  controller_.OnPagePanelMessage(shell_ + 50, 1, "{}");
  host_.RunTasks();
  EXPECT_TRUE(host_.page_panel_log.empty());
  EXPECT_TRUE(host_.posts.empty());
}

// A panel that is not a History panel (a Peek backdrop may share the shell):
// neither its ready nor its query reaches the history.
TEST_F(HistoryPagesControllerTest, AnotherPanelsPageIsNotAHistoryPage) {
  Start();
  Ready(shell_, 99);
  Ask(shell_, 99);
  EXPECT_TRUE(history_.queries.empty());
  EXPECT_TRUE(Posted(shell_, 99).empty());
}

// The page's ready is answered through its own panel (Mac
// NativeHistoryViewController.swift:30-44: the page reads the window's
// profile).
// And told its panel, which names it in its icon paths.
TEST_F(HistoryPagesControllerTest, ReadyTellsThatPanelsPageToStart) {
  Start();
  Ready(shell_, 1);
  EXPECT_TRUE(
      SameMessages((Log{kProfileMessage, Icons(1)}), Posted(shell_, 1)));
}

// A favicon the framework fetched for a Browser has landed
// (kFaviconReady, or a kBulk it was folded into: phi_framework_impl.cc
// FoldReason): that Browser's History pages ask again for the rows still
// without an icon, as the pinned records do (pinned_actions.cc
// OnFaviconReady). Mac's loader answers each row when the icon comes
// (HistoryListView.swift:1052-1066).
TEST_F(HistoryPagesControllerTest, AFaviconReadyReachesThatBrowsersPagesOnly) {
  source_.spaces.push_back(StyledSpace("s2"));
  source_.spaces[1].profile_id = "Profile 1";
  Start();
  const ShellId second = SecondWindow("Profile 1");
  ASSERT_NE(second, shell_);
  Ready(shell_, 1);
  Ready(second, 2);
  host_.panel_log.clear();
  Notice(kBrowser, WindowChangeReason::kFaviconReady);
  EXPECT_TRUE(SameMessages((Log{Icons(1)}), Posted(shell_, 1)));
  EXPECT_TRUE(Posted(second, 2).empty());
  Notice(200, WindowChangeReason::kBulk);
  EXPECT_TRUE(SameMessages((Log{Icons(1)}), Posted(shell_, 1)));
  EXPECT_TRUE(SameMessages((Log{Icons(2)}), Posted(second, 2)));
  // Another reason carries no icon.
  Notice(kBrowser, WindowChangeReason::kTabs);
  Notice(kBrowser, WindowChangeReason::kNavigation);
  EXPECT_TRUE(SameMessages((Log{Icons(1)}), Posted(shell_, 1)));
}

// "/historyicon/<panel>/<epoch>/<percent-encoded url>.png" is the
// favicon of a page URL (FaviconForUrlBgra) from the
// panel's own Browser, as Mac asks with the row's profile
// (ChromiumHistoryProvider.swift:214-223), not from the Browser its window
// presents now. The epoch only names the file.
TEST_F(HistoryPagesControllerTest, TheHistoryIconIsFromThePanelsOwnBrowser) {
  source_.spaces.push_back(StyledSpace("s2"));
  Start();
  tabs_.url_favicons["https://a.example/p?q=1"] = SolidFavicon(16, 8, 10);
  bool handled = false;
  controller_.OnShellKey(shell_, kBrowser, 0x32, kCtrl, &handled);  // Ctrl+2.
  host_.RunTasks();
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_EQ(host_.presented_now[shell_], 200);
  tabs_.calls.clear();
  bool found = false;
  const std::string png =
      Fetch("/historyicon/1/0/https%3A%2F%2Fa.example%2Fp%3Fq%3D1.png", &found);
  ASSERT_TRUE(found);
  const FaviconBitmap& bitmap = tabs_.url_favicons["https://a.example/p?q=1"];
  EXPECT_EQ(EncodePngFromBgra(bitmap.bgra.data(), 16, 8), png);
  EXPECT_EQ(1, tabs_.CountCalls("favurl 100 https://a.example/p?q=1"));
  EXPECT_EQ(0, tabs_.CountCalls("favurl 200"));
  EXPECT_EQ(png, Fetch("/historyicon/1/7/https%3A%2F%2Fa.example%2Fp%3Fq%3D1"
                       ".png",
                       &found));
  EXPECT_TRUE(found);
}

TEST_F(HistoryPagesControllerTest,
       TheHistoryIconIsRefusedWhenItCannotBeServed) {
  Start();
  tabs_.url_favicons["https://a.example/"] = SolidFavicon(16, 16, 10);
  const auto icon = [](const std::string& rest) {
    return "/historyicon/1/0/" + rest;
  };
  bool found = true;
  // A URL without an icon (the framework starts fetching it).
  tabs_.calls.clear();
  EXPECT_EQ("", Fetch(icon("https%3A%2F%2Fb.example%2F.png"), &found));
  EXPECT_FALSE(found);
  EXPECT_EQ(1, tabs_.CountCalls("favurl 100 https://b.example/"));
  // A bitmap the PNG encoder cannot take.
  tabs_.url_favicons["https://c.example/"] = SolidFavicon(16, 16, 1);
  tabs_.url_favicons["https://c.example/"].bgra.resize(7);
  EXPECT_EQ("", Fetch(icon("https%3A%2F%2Fc.example%2F.png"), &found));
  EXPECT_FALSE(found);
  // Malformed paths and panels the controller does not hold are refused
  // without asking the framework.
  tabs_.calls.clear();
  for (const std::string& path :
       {std::string("/historyicon/"), icon(""), icon("x"), icon("x.jpg"),
        icon(".png"), icon("%zz.png"), icon("%2.png"),
        std::string("/historyicon/1/x/y.png"),
        std::string("/historyicon/1//y.png"), std::string("/historyicon/1/0"),
        std::string("/historyicon/0/0/y.png"),
        std::string("/historyicon/x/0/y.png"),
        std::string("/historyicon//0/y.png"),
        std::string("/historyicon/99/0/https%3A%2F%2Fa.example%2F.png"),
        std::string("/historyicon/4294967297/0/https%3A%2F%2Fa.example%2F"
                    ".png")}) {
    found = true;
    EXPECT_EQ("", Fetch(path, &found)) << path;
    EXPECT_FALSE(found) << path;
  }
  EXPECT_EQ(0, tabs_.CountCalls("favurl"));
  // A panel that is gone (its tab left the route).
  Change(kBrowser, ThreeTabs());
  tabs_.calls.clear();
  EXPECT_EQ("", Fetch(icon("https%3A%2F%2Fa.example%2F.png"), &found));
  EXPECT_FALSE(found);
  EXPECT_EQ(0, tabs_.CountCalls("favurl"));
}

TEST_F(HistoryPagesControllerTest, AQueryRunsForTheBrowsersProfile) {
  Start(HistoryFirst(), "Profile 1");
  Ask(shell_, 1);
  ASSERT_EQ(history_.queries.size(), 1u);
  EXPECT_EQ(history_.queries[0].profile, "Profile 1");
  Reply(100);
  EXPECT_TRUE(SameMessages((Log{kReplyMessage}), Posted(shell_, 1)));
}

// Mac :38-44: change notices are filtered by the window's profile.
TEST_F(HistoryPagesControllerTest, TwoProfilesPagesGetOnlyTheirOwn) {
  source_.spaces.push_back(StyledSpace("s2"));
  source_.spaces[1].profile_id = "Profile 1";
  Start();
  const ShellId second = SecondWindow("Profile 1");
  ASSERT_NE(second, shell_);
  Ask(shell_, 1);
  Ask(second, 2);
  ASSERT_EQ(history_.queries.size(), 2u);
  EXPECT_EQ(history_.queries[0].profile, "Default");
  EXPECT_EQ(history_.queries[1].profile, "Profile 1");
  Reply(101);
  EXPECT_TRUE(Posted(shell_, 1).empty());
  EXPECT_TRUE(SameMessages((Log{kReplyMessage}), Posted(second, 2)));
  Reply(100);
  EXPECT_TRUE(SameMessages((Log{kReplyMessage}), Posted(shell_, 1)));
  controller_.OnHistoryChanged("Profile 1", 0);
  EXPECT_TRUE(SameMessages((Log{kReplyMessage}), Posted(shell_, 1)));
  EXPECT_TRUE(
      SameMessages((Log{kReplyMessage, kChangedMessage}), Posted(second, 2)));
  controller_.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(
      SameMessages((Log{kReplyMessage, kChangedMessage}), Posted(shell_, 1)));
  EXPECT_TRUE(
      SameMessages((Log{kReplyMessage, kChangedMessage}), Posted(second, 2)));
}

// The page is gone with its panel: its running request is cancelled and a
// late reply or notice reaches nobody.
TEST_F(HistoryPagesControllerTest, LeavingTheRouteRemovesThePage) {
  Start();
  Ask(shell_, 1);
  TabsSnapshot left = HistoryFirst();
  left.items[0].url = "http://127.0.0.1:8000/a.html";
  left.items[0].visible_url = left.items[0].url;
  Change(kBrowser, left);
  EXPECT_EQ(history_.cancels,
            (std::vector<std::pair<std::string, int64_t>>{{"Default", 100}}));
  Reply(100);
  controller_.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

TEST_F(HistoryPagesControllerTest, TheTabClosingRemovesThePage) {
  Start();
  Ask(shell_, 1);
  TabsSnapshot two = HistoryFirst();
  two.items.erase(two.items.begin());
  two.items[0].active = true;
  Change(kBrowser, two);
  EXPECT_EQ(history_.cancels,
            (std::vector<std::pair<std::string, int64_t>>{{"Default", 100}}));
  Reply(100);
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

TEST_F(HistoryPagesControllerTest, TheShellClosingRemovesThePage) {
  Start();
  Ask(shell_, 1);
  host_.dead.insert(shell_);
  controller_.OnShellClosed(shell_);
  EXPECT_EQ(history_.cancels,
            (std::vector<std::pair<std::string, int64_t>>{{"Default", 100}}));
  Reply(100);
  controller_.OnHistoryChanged("Default", 0);
  EXPECT_EQ(host_.dead_id_calls, 0);
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

// Back to the route: a new panel is a new page; the old id gets nothing.
TEST_F(HistoryPagesControllerTest, ComingBackToTheRouteMakesANewPage) {
  Start();
  TabsSnapshot left = HistoryFirst();
  left.items[0].url = "http://127.0.0.1:8000/a.html";
  left.items[0].visible_url = left.items[0].url;
  Change(kBrowser, left);
  Change(kBrowser, HistoryFirst());
  Ask(shell_, 1);
  EXPECT_TRUE(history_.queries.empty());
  Ask(shell_, 2);
  ASSERT_EQ(history_.queries.size(), 1u);
  Reply(100);
  controller_.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(Posted(shell_, 1).empty());
  EXPECT_TRUE(
      SameMessages((Log{kReplyMessage, kChangedMessage}), Posted(shell_, 2)));
}

// The framework's two history callbacks arrive at the delegate, which also
// hands the shell its history calls.
TEST_F(HistoryPagesControllerTest, TheDelegateForwardsTheHistoryCallbacks) {
  FakeHistoryBackend backend;
  ClientDelegate delegate;
  delegate.SetHistoryBackendForTest(&backend);
  delegate.SetShell(&controller_);
  controller_.SetCommandHost(&commands_);
  Start();
  Ask(shell_, 1);
  ASSERT_EQ(backend.queries.size(), 1u);
  EXPECT_TRUE(history_.queries.empty());
  delegate.OnHistoryReply(100, 0, kPayload);
  delegate.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(
      SameMessages((Log{kReplyMessage, kChangedMessage}), Posted(shell_, 1)));
}

// Answer A: a menu of the overlay open while the History tab is made the
// active one keeps the keyboard.
TEST_F(HistoryPagesControllerTest, AnOpenMenuKeepsTheKeyboard) {
  Start(HistoryFirst(2));
  Page(
      "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
      "\"height\":24}");
  ASSERT_TRUE(controller_.overlay().MenuOpen(shell_));
  host_.page_panel_log.clear();
  Change(kBrowser, HistoryFirst(1));
  EXPECT_EQ(host_.page_panel_log,
            (Log{Create(1), Show(1, kBrowser, 1, /*focus=*/false)}));
}

// ---- The delete confirmation (Mac NativeHistoryViewController.swift:74-96)

constexpr char kConfirm[] =
    R"({"v":1,"type":"history_confirm_delete","id":5,"count":2})";

// The last dialog the overlay was told to open for `shell`: "" for none.
std::string LastDialog(const FakeOverlayPort& port, ShellId shell) {
  for (size_t i = port.posts.size(); i-- > 0;) {
    const std::string& json = port.posts[i].json;
    if (port.posts[i].shell == shell &&
        json.find("\"type\":\"open\"") != std::string::npos &&
        json.find("\"kind\":\"dialog\"") != std::string::npos) {
      return json;
    }
  }
  return "";
}
uint32_t IdOf(const std::string& open) {
  return OverlayId(open);
}

// The window's own dialog, with Mac's words: no button is the default, so
// Return never deletes (PhiAlert.swift:281-283; the keyboard lands on the
// first button, Cancel); Delete is destructive.
TEST_F(HistoryPagesControllerTest, ADeleteIsConfirmedInTheWindowsDialog) {
  Start();
  controller_.OnPagePanelMessage(shell_, 1, kConfirm);
  host_.RunTasks();
  const std::string dialog = LastDialog(port_, shell_);
  ASSERT_FALSE(dialog.empty());
  EXPECT_NE(dialog.find(R"("title":"Delete 2 items from History?")"),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find(R"("body":"This action can't be undone.")"),
            std::string::npos)
      << dialog;
  EXPECT_TRUE(JsonEq(R"([{"id":"cancel","label":"Cancel"},)"
                     R"({"id":"delete","label":"Delete",)"
                     R"("destructive":true}])",
                     OverlayMember(dialog, "buttons")));
  EXPECT_TRUE(Posted(shell_, 1).empty());

  controller_.OnOverlayMessage(
      shell_, ("{\"v\":1,\"type\":\"button\",\"id\":" +
               std::to_string(IdOf(dialog)) + ",\"button\":\"delete\"}")
                  .c_str());
  host_.RunTasks();
  EXPECT_TRUE(SameMessages((Log{R"({"v":1,"type":"history_confirmed","id":5,)"
                                R"("confirmed":true})"}),
                           Posted(shell_, 1)));
}

// Escape and Cancel delete nothing (Mac's alert: Escape cancels).
TEST_F(HistoryPagesControllerTest, EscapeOrCancelDeclinesTheDelete) {
  Start();
  const char* answers[] = {
      R"(,"type":"dismiss","reason":"escape"})",
      R"(,"type":"button","button":"cancel"})",
  };
  for (const char* answer : answers) {
    controller_.OnPagePanelMessage(shell_, 1, kConfirm);
    host_.RunTasks();
    const std::string dialog = LastDialog(port_, shell_);
    ASSERT_FALSE(dialog.empty());
    controller_.OnOverlayMessage(
        shell_,
        ("{\"v\":1,\"id\":" + std::to_string(IdOf(dialog)) + answer).c_str());
    host_.RunTasks();
  }
  EXPECT_TRUE(SameMessages((Log{R"({"v":1,"type":"history_confirmed","id":5,)"
                                R"("confirmed":false})",
                                R"({"v":1,"type":"history_confirmed","id":5,)"
                                R"("confirmed":false})"}),
                           Posted(shell_, 1)));
}

// A dialog already open refuses a second one: the page hears "no" at once
// instead of waiting for an answer that never comes.
TEST_F(HistoryPagesControllerTest, ARefusedDialogDeclinesAtOnce) {
  Start();
  controller_.OnPagePanelMessage(shell_, 1, kConfirm);
  host_.RunTasks();
  controller_.OnPagePanelMessage(shell_, 1, kConfirm);
  host_.RunTasks();
  EXPECT_TRUE(SameMessages((Log{R"({"v":1,"type":"history_confirmed","id":5,)"
                                R"("confirmed":false})"}),
                           Posted(shell_, 1)));
}

// ---- Opening visits --------------------------------------------------------

constexpr char kOpenHere[] = R"({"v":1,"type":"history_open_here","id":3,)"
                             R"("url":"http://127.0.0.1:8000/a.html"})";
constexpr char kOpenTabs[] =
    R"({"v":1,"type":"history_open_tabs","id":4,"pages":[)"
    R"({"url":"http://127.0.0.1:8000/a.html","title":"A"},)"
    R"({"url":"http://127.0.0.1:8000/b.html","title":"B"}]})";

class HistoryOpenControllerTest : public HistoryPagesControllerTest {
 protected:
  void Send(int32_t panel, const char* json) {
    tabs_.calls.clear();
    controller_.OnPagePanelMessage(shell_, panel, json);
    host_.RunTasks();
  }
  // The tab backend's calls less its reads.
  Log Acts() const {
    Log acts;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot ", 0) != 0 && call.rfind("favicon ", 0) != 0) {
        acts.push_back(call);
      }
    }
    return acts;
  }
};

// Mac NativeHistoryViewController.swift:28-34: the History page's own tab
// loads the visit, as the address bar does (Navigate: a typed load, routed
// by URL rules); the page is told nothing (NativeHistoryModel.swift:550-557).
TEST_F(HistoryOpenControllerTest, OpenHereNavigatesTheActiveHistoryTab) {
  Start();
  host_.posts.clear();
  Send(1, kOpenHere);
  EXPECT_EQ(Acts(), (Log{"navigate 100 http://127.0.0.1:8000/a.html"}));
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

// Mac navigates its host tab whether or not it is the active one; Linux's
// Navigate reaches only the active tab, so the History tab is made active
// first (a Linux choice).
TEST_F(HistoryOpenControllerTest, OpenHereActivatesAnInactiveHistoryTabFirst) {
  Start(Split(HistoryFirst(2), 1, 2));
  ASSERT_EQ(host_.page_panel_log.size(), 2u);
  Send(1, kOpenHere);
  EXPECT_EQ(Acts(), (Log{"activate 100 1",
                         "navigate 100 http://127.0.0.1:8000/a.html"}));
}

// A refused activation loads nothing in another tab.
TEST_F(HistoryOpenControllerTest, ARefusedActivationNavigatesNothing) {
  Start(Split(HistoryFirst(2), 1, 2));
  tabs_.actions_succeed = false;
  Send(1, kOpenHere);
  EXPECT_EQ(Acts(), (Log{"activate 100 1"}));
}

// Mac BrowserState.swift:6711-6727: one batch at the new-tab position (the
// end at "At the bottom"), then the first page that opened is made active;
// the page hears which opened.
TEST_F(HistoryOpenControllerTest,
       OpenTabsIsOneBatchAtTheEndThenTheFirstActive) {
  Start();
  Send(1, kOpenTabs);
  EXPECT_EQ(Acts(), (Log{"background_batch 100 http://127.0.0.1:8000/a.html|A "
                         "http://127.0.0.1:8000/b.html|B before 0",
                         "activate 100 9000"}));
  EXPECT_TRUE(SameMessages(
      (Log{R"({"v":1,"type":"history_opened","id":4,"opened":[0,1]})"}),
      Posted(shell_, 1)));
}

// "At the top": the batch goes before the first tab of the normal list
// (Mac :6715-6717 normalTabs.first).
TEST_F(HistoryOpenControllerTest, AtTheTopTheBatchGoesBeforeTheFirstNormalTab) {
  Start();
  controller_.SetNewTabsAtTop(true);
  Send(1, kOpenTabs);
  ASSERT_FALSE(Acts().empty());
  EXPECT_EQ(Acts()[0],
            "background_batch 100 http://127.0.0.1:8000/a.html|A "
            "http://127.0.0.1:8000/b.html|B before 1");
}

// The framework opened only the second page: it is the one made active.
TEST_F(HistoryOpenControllerTest, TheFirstPageThatOpenedIsMadeActive) {
  Start();
  tabs_.batch_answer = {0, 77};
  Send(1, kOpenTabs);
  EXPECT_EQ(Acts().back(), "activate 100 77");
  EXPECT_TRUE(SameMessages(
      (Log{R"({"v":1,"type":"history_opened","id":4,"opened":[1]})"}),
      Posted(shell_, 1)));
}

// The framework answered "{}": none opened, nothing made active.
TEST_F(HistoryOpenControllerTest, ABatchThatOpenedNothingSaysNoneOpened) {
  Start();
  tabs_.background_succeeds = false;
  Send(1, kOpenTabs);
  EXPECT_EQ(Acts().size(), 1u);
  EXPECT_TRUE(SameMessages(
      (Log{R"({"v":1,"type":"history_opened","id":4,"opened":[]})"}),
      Posted(shell_, 1)));
}

// A panel that is not a History panel, one that is gone, a dead shell:
// nothing is opened and nothing is answered.
TEST_F(HistoryOpenControllerTest, OpensOfNoLivePageDoNothing) {
  Start();
  Send(99, kOpenHere);
  Send(99, kOpenTabs);
  EXPECT_TRUE(Acts().empty());
  // The tab leaves the route: its panel and page go.
  TabsSnapshot left = HistoryFirst();
  left.items[0].url = "http://127.0.0.1:8000/z.html";
  Change(kBrowser, left);
  Send(1, kOpenHere);
  Send(1, kOpenTabs);
  EXPECT_TRUE(Acts().empty());
  EXPECT_TRUE(Posted(shell_, 1).empty() ||
              Posted(shell_, 1).back().find("history_opened") ==
                  std::string::npos);
}

TEST_F(HistoryOpenControllerTest, ADeadShellsPageOpensNothing) {
  Start();
  host_.dead.insert(shell_);
  controller_.OnShellClosed(shell_);
  Send(1, kOpenHere);
  Send(1, kOpenTabs);
  EXPECT_TRUE(Acts().empty());
  EXPECT_EQ(host_.dead_id_calls, 0);
}

// ---- Open in New Window ----------------------------------------------------

class OpenGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

std::string OpenWindowJson(const std::vector<std::string>& urls) {
  std::string json = R"({"v":1,"type":"history_open_window","id":6,"urls":[)";
  for (size_t i = 0; i < urls.size(); ++i) {
    json += (i ? ",\"" : "\"") + urls[i] + "\"";
  }
  return json + "]}";
}

constexpr char kA[] = "http://127.0.0.1:8000/a.html";
constexpr char kB[] = "http://127.0.0.1:8000/b.html";
constexpr char kC[] = "http://127.0.0.1:8000/c.html";

// Mac NativeHistoryViewController.swift:120-123 -> PhiChromiumBridge.mm:
// 1808-1826 -> phi_browser_proxy_factory.cc:132-172: a new Phi window of
// the History window's profile, on the Space Mac's key slot shows when it
// is bound to that profile (PhiChromiumCoordinator.swift:3114-3127,
// SpaceManager.swift:4582-4605).
class HistoryOpenWindowControllerTest : public HistoryOpenControllerTest {
 protected:
  HistoryOpenWindowControllerTest() {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetAccessGate(&gate_);
  }
  void OpenWindow(const std::vector<std::string>& urls, int32_t panel = 1) {
    creates_ = host_.create_calls;
    requests_ = instances_.requested_profiles.size();
    Send(panel, OpenWindowJson(urls).c_str());
  }
  bool MadeAWindow() const {
    return host_.create_calls == creates_ + 1 &&
           instances_.requested_profiles.size() == requests_ + 1;
  }
  // The new window's Browser 500 comes holding `tabs` (none by default);
  // `meanwhile` holds when its pages are opened (a tab closed in between).
  ShellId Announce(const TabsSnapshot& tabs = TabsSnapshot(),
                   std::optional<TabsSnapshot> meanwhile = std::nullopt) {
    tabs_.windows[500] = tabs;
    tabs_.calls.clear();
    commands_.calls.clear();
    const ShellId made =
        framework_.RequestedBrowser(500, instances_.next_token - 1, "Default");
    if (meanwhile) {
      tabs_.windows[500] = *meanwhile;
    }
    host_.RunTasks();
    return made;
  }
  // One tab, id 50, at `url` (its own New Tab page by default).
  static TabsSnapshot OwnTab(const char* url = "chrome://newtab/") {
    TabsSnapshot snapshot;
    TabItem tab;
    tab.id = 50;
    tab.url = url;
    tab.title = "New Tab";
    tab.active = true;
    snapshot.items.push_back(tab);
    return snapshot;
  }
  // The Space `browser` was last bound to.
  std::string BoundSpaceOf(int64_t browser) const {
    std::string space;
    for (const auto& [window, bound] : instances_.bound) {
      if (window == browser) {
        space = bound;
      }
    }
    return space;
  }
  // The tab backend's opens, loads in place and activations.
  Log Opens() const {
    Log opens;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open", 0) == 0 || call.rfind("activate ", 0) == 0 ||
          call.rfind("inplace ", 0) == 0 ||
          call.rfind("navigate_bypass ", 0) == 0) {
        opens.push_back(call);
      }
    }
    return opens;
  }
  OpenGate gate_;
  int creates_ = 0;
  size_t requests_ = 0;
};

// One URL: a new window on the window's current Space, its Browser asked
// for in that Space's profile, the URL opened in it when it comes (the
// first navigation makes the window, :155-161); the source window keeps
// its tabs.
TEST_F(HistoryOpenWindowControllerTest, OneUrlOpensInANewWindowOnTheSpace) {
  Start();
  host_.posts.clear();
  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  EXPECT_TRUE(Opens().empty());
  const ShellId made = Announce();
  ASSERT_NE(made, 0);
  EXPECT_NE(made, shell_);
  EXPECT_EQ(BoundSpaceOf(500), "default-space");
  EXPECT_EQ(commands_.calls, (Log{"new_tab 500 '" + std::string(kA) + "'"}));
  EXPECT_TRUE(Opens().empty());
  EXPECT_EQ(BoundSpaceOf(kBrowser), "default-space");
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

// The middle of a switch to a Space of the same profile: the sidebar's
// Space (Mac keySlot.activeSpaceId, kept as it is bound to the profile).
TEST_F(HistoryOpenWindowControllerTest,
       MidSwitchToTheSameProfileTakesTheNewSpace) {
  Start();
  Page(R"({"v":1,"type":"space_select","space_id":"s2"})");
  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  Announce();
  EXPECT_EQ(BoundSpaceOf(500), "s2");
}

// The middle of a switch to a Space of another profile: the Space of the
// History tab's Browser, which is bound to the page's profile (Mac
// spaceId(boundTo:preferring:) re-resolves to a Space of that profile).
TEST_F(HistoryOpenWindowControllerTest,
       MidSwitchToAnotherProfileTakesTheHistoryBrowsersSpace) {
  Start();
  Page(R"({"v":1,"type":"space_select","space_id":"s3"})");
  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  Announce();
  EXPECT_EQ(BoundSpaceOf(500), "default-space");
}

// Three URLs: each opens in order as a tab of the new Browser, then the
// first one's tab is made active (Mac opens 2..N as
// background tabs that load at once, :166-171, which Linux has no call for).
TEST_F(HistoryOpenWindowControllerTest,
       ThreeUrlsOpenInOrderThenTheFirstIsActive) {
  Start();
  OpenWindow({kA, kB, kC});
  ASSERT_TRUE(MadeAWindow());
  Announce();
  EXPECT_EQ(Opens(),
            (Log{"open 500 " + std::string(kA), "open 500 " + std::string(kB),
                 "open 500 " + std::string(kC), "activate 500 9000"}));
  EXPECT_TRUE(commands_.calls.empty());
}

// Mac's first navigation makes the window (phi_browser_proxy_factory.cc:
// 155-161): one row. The requested Browser comes with its own New Tab page
// as its one tab: the first page is loaded into it in place, no extra row,
// exempt from the Space's URL rules: Mac's Navigate() carries a user gesture
// before the tab is in a strip, which the routing throttle lets through
// (phi_space_routing_navigation_throttle.cc:103-110, :690-699).
TEST_F(HistoryOpenWindowControllerTest, OneUrlIsLoadedIntoTheOwnNewTabPage) {
  Start();
  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  Announce(OwnTab());
  EXPECT_EQ(Opens(), (Log{"navigate_bypass 500 " + std::string(kA)}));
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(HistoryOpenWindowControllerTest,
       ThreeUrlsStartInTheOwnNewTabPageThenItIsActive) {
  Start();
  OpenWindow({kA, kB, kC});
  ASSERT_TRUE(MadeAWindow());
  Announce(OwnTab());
  EXPECT_EQ(Opens(), (Log{"navigate_bypass 500 " + std::string(kA),
                          "open 500 " + std::string(kB),
                          "open 500 " + std::string(kC), "activate 500 50"}));
}

// Two tabs, or one that is not a New Tab page: a new tab as before, and the
// tabs the request did not make are left alone.
TEST_F(HistoryOpenWindowControllerTest, AnyOtherFirstTabKeepsANewTab) {
  Start();
  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  TabsSnapshot two = OwnTab();
  two.items.push_back(two.items[0]);
  two.items[1].id = 51;
  two.items[1].active = false;
  Announce(two);
  EXPECT_TRUE(Opens().empty());
  EXPECT_EQ(commands_.calls, (Log{"new_tab 500 '" + std::string(kA) + "'"}));

  OpenWindow({kA});
  ASSERT_TRUE(MadeAWindow());
  Announce(OwnTab("http://127.0.0.1:8000/z.html"));
  EXPECT_TRUE(Opens().empty());
  EXPECT_EQ(commands_.calls, (Log{"new_tab 500 '" + std::string(kA) + "'"}));
}

// The New Tab page closed before the pages open: new tabs as before.
TEST_F(HistoryOpenWindowControllerTest, AClosedOwnTabKeepsNewTabs) {
  Start();
  OpenWindow({kA, kB});
  ASSERT_TRUE(MadeAWindow());
  Announce(OwnTab(), TabsSnapshot());
  EXPECT_EQ(Opens(), (Log{"open 500 " + std::string(kA),
                          "open 500 " + std::string(kB), "activate 500 9000"}));
}

// The first page did not open: the others still do, nothing is activated.
TEST_F(HistoryOpenWindowControllerTest,
       AFirstPageThatDidNotOpenIsNotActivated) {
  Start();
  OpenWindow({kA, kB});
  ASSERT_TRUE(MadeAWindow());
  tabs_.opens_succeed = false;
  Announce();
  EXPECT_EQ(Opens(), (Log{"open 500 " + std::string(kA),
                          "open 500 " + std::string(kB)}));
}

// Nothing opens, and nothing is shown or posted (Mac's call is void,
// NativeHistoryViewController.swift:120-123): the gate shut, 51 URLs, an
// unsafe URL, a panel that is not a History one.
TEST_F(HistoryOpenWindowControllerTest, WhatCannotOpenMakesNoWindow) {
  Start();
  host_.posts.clear();
  gate_.open = false;
  OpenWindow({kA});
  EXPECT_EQ(host_.create_calls, creates_);
  gate_.open = true;
  std::vector<std::string> many;
  many.reserve(51);
  for (int i = 0; i < 51; ++i) {
    many.push_back("http://127.0.0.1/" + std::to_string(i));
  }
  OpenWindow(many);
  EXPECT_EQ(host_.create_calls, creates_);
  OpenWindow({kA, "chrome://settings/"});
  EXPECT_EQ(host_.create_calls, creates_);
  OpenWindow({kA}, /*panel=*/99);
  EXPECT_EQ(host_.create_calls, creates_);
  EXPECT_EQ(instances_.requested_profiles.size(), requests_);
  EXPECT_TRUE(Posted(shell_, 1).empty());
}

class HistoryPagesIncognitoSpaceTest
    : public incognito_space_test::IncognitoSpaceTest {
 protected:
  HistoryPagesIncognitoSpaceTest() {
    // Page panels made and shown as shell header rule 58 says.
    host_.next_page_panel = 1;
    host_.show_page_panel_by_rule = true;
  }
};

// Mac :1928-1931: an Incognito Space shows no page either.
TEST_F(HistoryPagesIncognitoSpaceTest,
       AnIncognitoSpacesHistoryTabShowsNoPanel) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  ASSERT_EQ(PresentedIn(first_), 200);
  host_.page_panel_log.clear();
  TabsSnapshot history = ThreeTabs();
  history.items[0].url = kHistory;
  history.items[0].visible_url = kHistory;
  tabs_.windows[200] = history;
  ViewOf view(200, history);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  host_.RunTasks();
  EXPECT_TRUE(host_.page_panel_log.empty());
}

// ---- Archived Tabs ---------------------------------------------------------

constexpr char kArchived[] = "chrome://history/archived";
constexpr char kVisitsSubpage[] =
    R"({"v":1,"type":"history_subpage","subpage":"visits"})";
constexpr char kArchivedSubpage[] =
    R"({"v":1,"type":"history_subpage","subpage":"archived"})";
constexpr char kArchiveQuery[] =
    R"({"v":1,"type":"archive_query","id":4,"query":{"keyword":"",)"
    R"("host":"","begin":0,"end":1700086400,"source":"","cursor":"",)"
    R"("limit":150}})";

// No store open: every query and restore is answered "unavailable".
class NoStoreArchiveSource final : public ArchivePagesPort {
 public:
  TabArchiveStore* Store() override { return nullptr; }
  std::set<std::string> ClosingRecordIds() override { return {}; }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string&) override {
    return std::nullopt;
  }
  void Restore(const std::vector<std::string>&,
               const std::string&,
               std::function<void(const ArchiveRestoreResult&)> done) override {
    done(ArchiveRestoreResult{ArchiveRestoreError::kUnavailable, {}});
  }
};

class ArchivePagesControllerTest : public HistoryPagesControllerTest {
 protected:
  ArchivePagesControllerTest() { controller_.SetArchiveSource(&archive_); }
  ~ArchivePagesControllerTest() override {
    controller_.SetArchiveSource(nullptr);
  }

  NoStoreArchiveSource archive_;
};

TabsSnapshot ArchivedFirst() {
  TabsSnapshot snapshot = HistoryFirst();
  snapshot.items[0].url = kArchived;
  snapshot.items[0].visible_url = kArchived;
  return snapshot;
}

// The page is told its sub-page before it starts (Mac
// NativeHistoryViewController.swift:22-25 makes it with the sub-page).
TEST_F(ArchivePagesControllerTest, ReadyTellsTheSubPageThenTheProfile) {
  Start();
  Ready(shell_, 1);
  EXPECT_TRUE(SameMessages((Log{kVisitsSubpage, kProfileMessage, Icons(1)}),
                           Posted(shell_, 1)));
}

TEST_F(ArchivePagesControllerTest, AnArchivedAddressTellsArchived) {
  Start(ArchivedFirst());
  Ready(shell_, 1);
  EXPECT_TRUE(SameMessages((Log{kArchivedSubpage, kProfileMessage, Icons(1)}),
                           Posted(shell_, 1)));
}

// The address moving to the other sub-page keeps the panel and tells it
// (a Linux choice).
TEST_F(ArchivePagesControllerTest, TheAddressMovingTellsTheSamePanel) {
  Start();
  Ready(shell_, 1);
  host_.page_panel_log.clear();
  Change(kBrowser, ArchivedFirst());
  EXPECT_TRUE(SameMessages(
      (Log{kVisitsSubpage, kProfileMessage, Icons(1), kArchivedSubpage}),
      Posted(shell_, 1)));
  for (const std::string& line : host_.page_panel_log) {
    EXPECT_EQ(line.rfind("destroy:", 0), std::string::npos) << line;
    EXPECT_EQ(line.rfind("create:", 0), std::string::npos) << line;
  }
}

// An archive query of the panel's page is answered on its panel.
TEST_F(ArchivePagesControllerTest, AnArchiveQueryIsAnsweredOnItsPanel) {
  Start();
  controller_.OnPagePanelMessage(shell_, 1, kArchiveQuery);
  host_.RunTasks();
  EXPECT_EQ(Posted(shell_, 1),
            (Log{R"({"id":4,"result":null,"status":6,"type":"archive_reply",)"
                 R"("v":1})"}));
  EXPECT_TRUE(history_.queries.empty());
}

TEST_F(ArchivePagesControllerTest, ArchivesChangedReachesThePage) {
  Start();
  controller_.OnArchivesChanged();
  host_.RunTasks();
  EXPECT_TRUE(SameMessages((Log{R"({"v":1,"type":"archive_changed"})"}),
                           Posted(shell_, 1)));
}

// The archived tabs' delete is confirmed in the window's dialog with Mac's
// title and body, Cancel and a destructive Delete and no default button
// (NativeHistoryViewController.swift:74-96, NativeHistoryModel.swift:17).
TEST_F(ArchivePagesControllerTest, AnArchiveDeleteIsConfirmedInTheDialog) {
  Start();
  controller_.OnPagePanelMessage(
      shell_, 1, R"({"v":1,"type":"archive_confirm_delete","id":5,"count":2})");
  host_.RunTasks();
  const std::string dialog = LastDialog(port_, shell_);
  ASSERT_FALSE(dialog.empty());
  EXPECT_NE(dialog.find(R"("title":"Delete 2 archived tabs?")"),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find(R"("body":"This action can't be undone.")"),
            std::string::npos)
      << dialog;
  EXPECT_TRUE(JsonEq(R"([{"id":"cancel","label":"Cancel"},)"
                     R"({"id":"delete","label":"Delete",)"
                     R"("destructive":true}])",
                     OverlayMember(dialog, "buttons")));

  controller_.OnOverlayMessage(
      shell_, ("{\"v\":1,\"type\":\"button\",\"id\":" +
               std::to_string(IdOf(dialog)) + ",\"button\":\"delete\"}")
                  .c_str());
  host_.RunTasks();
  EXPECT_TRUE(SameMessages((Log{R"({"v":1,"type":"archive_confirmed","id":5,)"
                                R"("confirmed":true})"}),
                           Posted(shell_, 1)));
}

}  // namespace
}  // namespace phi_client
