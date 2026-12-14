// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads tabs' page panels in the shell controller: a tab at
// chrome://downloads (Mac isDownloadsURL, CommandDispatcher.swift:80-83)
// shows the client's downloads page (Mac's All Downloads list,
// AllDownloadsListView.swift) over its pane, by the History page's rules,
// and each panel's page is connected to the downloads of every regular
// profile through the shell interface's rule 60 (DownloadsPages). Not off
// the record: Chromium's own page stays there. Driven through the
// controller's public interface with the fake shell host.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_history_backend.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/message_list.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using phi_framework::WindowChangeReason;

constexpr int64_t kBrowser = 100;
constexpr int64_t kIncognito = 300;
constexpr char kDownloads[] = "chrome://downloads/";
constexpr char kHistory[] = "chrome://history/";
constexpr char kChromiumTitle[] = "Download history";
constexpr char kQuery[] = R"({"v":1,"type":"downloads_query","request":3,)"
                          R"("profileIds":["Default","Profile 2"]})";
constexpr char kAction[] =
    R"({"v":1,"type":"downloads_action","profileId":"Default","guid":"g1",)"
    R"("action":"pause"})";
constexpr char kHistoryQuery[] =
    R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
    R"("keyword":"","host":"","begin":0,"end":1700086400,)"
    R"("cursor":"","limit":150}})";
constexpr char kProfiles[] =
    R"({"v":1,"type":"downloads_profiles","profiles":[)"
    R"({"id":"Default","name":"Person 1"},{"id":"Profile 2","name":"Work"}]})";
constexpr char kReply[] =
    R"({"v":1,"type":"downloads_reply","request":3,"items":[],"failed":[]})";
constexpr char kEvent[] =
    R"({"v":1,"type":"downloads_event","profileId":"Default","guid":"g1",)"
    R"("event":"removed","item":null})";
constexpr char kHistoryProfile[] = R"({"v":1,"type":"history_profile"})";
constexpr char kHistoryIcons[] = R"({"v":1,"type":"history_icons","panel":1})";

// Tabs 1-3 of ThreeTabs with tab 1 at `url_1` (and tab 2 at `url_2` when
// given), `active` the active one.
TabsSnapshot Tabs(const std::string& url_1,
                  int32_t active = 1,
                  const std::string& url_2 = "") {
  TabsSnapshot snapshot = ThreeTabs();
  snapshot.items[0].url = url_1;
  snapshot.items[0].visible_url = url_1;
  snapshot.items[0].title = kChromiumTitle;
  if (!url_2.empty()) {
    snapshot.items[1].url = url_2;
    snapshot.items[1].visible_url = url_2;
  }
  for (TabItem& item : snapshot.items) {
    item.active = item.id == active;
  }
  return snapshot;
}

// `snapshot` with tabs 1 and 2 in one split.
TabsSnapshot Split(TabsSnapshot snapshot) {
  snapshot.items[0].split_id = "sp";
  snapshot.items[1].split_id = "sp";
  TabSplit pair;
  pair.id = "sp";
  pair.tabs = {1, 2};
  snapshot.splits = {pair};
  return snapshot;
}

std::vector<ProfileInfo> TwoProfiles() {
  ProfileInfo person;
  person.id = "Default";
  person.name = "Person 1";
  ProfileInfo work;
  work.id = "Profile 2";
  work.name = "Work";
  return {person, work};
}

class DownloadsPagesControllerTest : public testing::Test {
 protected:
  DownloadsPagesControllerTest() : controller_(&host_, &NoResource, 10, 10) {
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
    controller_.SetProfiles(TwoProfiles());
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start(const TabsSnapshot& tabs = Tabs(kDownloads)) {
    tabs_.windows[kBrowser] = tabs;
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell_);
    framework_.ChromiumBrowser(kBrowser, "Default");
    host_.RunTasks();
    return shell_;
  }
  void Change(int64_t window, const TabsSnapshot& snapshot) {
    tabs_.windows[window] = snapshot;
    ViewOf view(window, snapshot);
    controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
    host_.RunTasks();
  }
  void Ready(int32_t panel) {
    controller_.OnPagePanelReady(shell_, panel);
    host_.RunTasks();
  }
  void Send(int32_t panel, const char* json) {
    controller_.OnPagePanelMessage(shell_, panel, json);
    host_.RunTasks();
  }
  void Reply(int64_t request) {
    controller_.OnProfileDownloadsReply(request, "[]", "[]");
    host_.RunTasks();
  }
  void Event() {
    controller_.OnProfileDownloadEvent("Default", "g1",
                                       phi_framework::kPhiDownloadRemoved, "");
    host_.RunTasks();
  }
  // What was posted to page panel `panel` of `shell` (default: the first).
  std::vector<std::string> Posted(int32_t panel, ShellId shell = 0) const {
    const std::string prefix =
        "post-page:" + std::to_string(shell ? shell : shell_) + ":" +
        std::to_string(panel) + ":";
    std::vector<std::string> posted;
    for (const std::string& line : host_.panel_log) {
      if (line.rfind(prefix, 0) == 0) {
        posted.push_back(line.substr(prefix.size()));
      }
    }
    return posted;
  }
  std::string S() const { return std::to_string(shell_); }
  std::string Create(int32_t panel, const char* page = "downloads") const {
    return "create:" + S() + ":" + page + ".html:" + std::to_string(panel);
  }
  std::string Show(int32_t panel, int32_t tab, bool focus = true) const {
    return "show:" + S() + ":" + std::to_string(panel) + ":" +
           std::to_string(kBrowser) + ":" + std::to_string(tab) +
           (focus ? ":0:focus" : ":0:nofocus");
  }
  // The last tabs slice posted to `shell`'s page.
  std::string LastTabs(ShellId shell) const {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::string& json = host_.posts[i].json;
      const size_t at = json.find("\"tabs\":{");
      if (host_.posts[i].shell == shell && at != std::string::npos) {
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

TEST_F(DownloadsPagesControllerTest,
       ADownloadsTabShownAloneGetsTheDownloadsPage) {
  Start();
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, 1)}));
}

// The phi:// address is rewritten before the navigation (edited_url.cc), so
// the tab's address is chrome://downloads; a typed address is shown by the
// snapshot of the change.
TEST_F(DownloadsPagesControllerTest, NavigatingTheShownTabToDownloadsShowsIt) {
  Start(ThreeTabs());
  EXPECT_TRUE(host_.page_panel_log.empty());
  Change(kBrowser, Tabs("chrome://downloads"));
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1), Show(1, 1)}));
}

// A History tab and a downloads tab in one split: a panel over each pane,
// each with its own page.
TEST_F(DownloadsPagesControllerTest, ASplitOfHistoryAndDownloadsShowsBoth) {
  Start(Tabs(kHistory, 1, kDownloads));
  EXPECT_EQ(host_.page_panel_log, (Log{Create(1, "history"), Show(1, 1)}));
  host_.page_panel_log.clear();
  Change(kBrowser, Split(Tabs(kHistory, 1, kDownloads)));
  EXPECT_EQ(host_.page_panel_log,
            (Log{Show(1, 1), Create(2), Show(2, 2, /*focus=*/false)}));
}

// The address goes from the History page to the downloads page in one tab:
// the History page goes (its request is cancelled), a downloads page comes.
TEST_F(DownloadsPagesControllerTest, HistoryToDownloadsReplacesThePage) {
  Start(Tabs(kHistory));
  Send(1, kHistoryQuery);
  ASSERT_EQ(history_.queries.size(), 1u);
  host_.page_panel_log.clear();
  Change(kBrowser, Tabs(kDownloads));
  EXPECT_EQ(host_.page_panel_log,
            (Log{"destroy:" + S() + ":1", Create(2), Show(2, 1)}));
  EXPECT_EQ(history_.cancels.size(), 1u);
  Ready(2);
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(2)));
}

// The page's ready is answered with the client's profile list, through that
// panel only (AllDownloadsListView.swift:93, :186-189).
TEST_F(DownloadsPagesControllerTest, ReadyPostsTheClientsProfilesToThatPanel) {
  Start(Tabs(kDownloads, 1, kDownloads));
  Change(kBrowser, Split(Tabs(kDownloads, 1, kDownloads)));
  Ready(1);
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(1)));
  EXPECT_TRUE(Posted(2).empty());
}

// A query reaches QueryProfileDownloads with the page's ids; the reply
// reaches the panel that asked, with the page's own request number.
TEST_F(DownloadsPagesControllerTest, AQueryIsAnsweredToThePanelThatAsked) {
  Start(Tabs(kDownloads, 1, kDownloads));
  Change(kBrowser, Split(Tabs(kDownloads, 1, kDownloads)));
  Ready(1);
  Ready(2);
  Send(1, kQuery);
  EXPECT_EQ(host_.download_queries, (Log{R"(["Default","Profile 2"])"}));
  Reply(host_.last_download_request);
  EXPECT_TRUE(SameMessages((Log{kProfiles, kReply}), Posted(1)));
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(2)));
}

// An event reaches every downloads page that said ready (the page keeps
// those of the profiles it shows, DownloadsManager.swift:279-280), and no
// History page.
TEST_F(DownloadsPagesControllerTest, AnEventReachesTheDownloadsPagesOnly) {
  // Tab 1 History, tabs 2 and 3 downloads: tab 1 alone, then split with
  // tab 2, then tab 3 alone, each made a panel (1, 2, 3).
  TabsSnapshot three = Tabs(kHistory, 1, kDownloads);
  three.items[2].url = kDownloads;
  three.items[2].visible_url = kDownloads;
  Start(three);
  Change(kBrowser, Split(three));
  TabsSnapshot third = three;
  for (TabItem& item : third.items) {
    item.active = item.id == 3;
  }
  Change(kBrowser, third);
  ASSERT_EQ(host_.page_panel_log.size(), 7u);  // 3 creates, 4 shows.
  Ready(1);
  Ready(2);
  Ready(3);
  Event();
  EXPECT_TRUE(SameMessages((Log{kHistoryProfile, kHistoryIcons}), Posted(1)));
  EXPECT_TRUE(SameMessages((Log{kProfiles, kEvent}), Posted(2)));
  EXPECT_TRUE(SameMessages((Log{kProfiles, kEvent}), Posted(3)));
  // A favicon that landed is told to the History page only.
  host_.panel_log.clear();
  ViewOf view(kBrowser, tabs_.windows[kBrowser]);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kFaviconReady);
  host_.RunTasks();
  EXPECT_TRUE(SameMessages((Log{kHistoryIcons}), Posted(1)));
  EXPECT_TRUE(Posted(2).empty());
  EXPECT_TRUE(Posted(3).empty());
}

TEST_F(DownloadsPagesControllerTest, AnActionReachesTheFramework) {
  Start();
  Ready(1);
  Send(1, kAction);
  EXPECT_EQ(host_.download_actions, (Log{"Default:g1:pause"}));
}

// Each page's messages reach its own channel only.
TEST_F(DownloadsPagesControllerTest, EachPanelsMessagesReachItsOwnChannel) {
  Start(Tabs(kHistory, 1, kDownloads));
  Change(kBrowser, Split(Tabs(kHistory, 1, kDownloads)));
  Ready(1);
  Ready(2);
  Send(1, kQuery);
  Send(1, kAction);
  EXPECT_TRUE(host_.download_queries.empty());
  EXPECT_TRUE(host_.download_actions.empty());
  Send(2, kHistoryQuery);
  EXPECT_TRUE(history_.queries.empty());
}

// The client's profile list changes (a profile made or renamed): every
// ready downloads page is told the new list (AllDownloadsListView.swift:
// 94-102).
TEST_F(DownloadsPagesControllerTest, AProfileListChangeReachesReadyPages) {
  Start();
  Ready(1);
  std::vector<ProfileInfo> renamed = TwoProfiles();
  renamed[1].name = "Office";
  controller_.SetProfiles(renamed);
  host_.RunTasks();
  EXPECT_TRUE(SameMessages(
      (Log{kProfiles, R"({"v":1,"type":"downloads_profiles","profiles":[)"
                      R"({"id":"Default","name":"Person 1"},)"
                      R"({"id":"Profile 2","name":"Office"}]})"}),
      Posted(1)));
}

// A profile made: the new list reaches the ready page.
TEST_F(DownloadsPagesControllerTest, AProfileMadeReachesReadyPages) {
  Start();
  Ready(1);
  std::vector<ProfileInfo> three = TwoProfiles();
  ProfileInfo made;
  made.id = "Profile 3";
  made.name = "Home";
  three.push_back(made);
  controller_.SetProfiles(three);
  host_.RunTasks();
  EXPECT_TRUE(SameMessages(
      (Log{kProfiles, R"({"v":1,"type":"downloads_profiles","profiles":[)"
                      R"({"id":"Default","name":"Person 1"},)"
                      R"({"id":"Profile 2","name":"Work"},)"
                      R"({"id":"Profile 3","name":"Home"}]})"}),
      Posted(1)));
}

// The page is gone with its panel: a late reply or event reaches nobody.
TEST_F(DownloadsPagesControllerTest, LeavingTheRouteRemovesThePage) {
  Start();
  Ready(1);
  Send(1, kQuery);
  Change(kBrowser, Tabs("http://127.0.0.1:8000/a.html"));
  Reply(host_.last_download_request);
  Event();
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(1)));
}

TEST_F(DownloadsPagesControllerTest, TheTabClosingRemovesThePage) {
  Start();
  Ready(1);
  Send(1, kQuery);
  TabsSnapshot two = Tabs(kDownloads);
  two.items.erase(two.items.begin());
  two.items[0].active = true;
  Change(kBrowser, two);
  Reply(host_.last_download_request);
  Event();
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(1)));
}

TEST_F(DownloadsPagesControllerTest, TheShellClosingRemovesThePage) {
  Start();
  Ready(1);
  Send(1, kQuery);
  controller_.OnShellClosed(shell_);
  Reply(host_.last_download_request);
  Event();
  EXPECT_TRUE(SameMessages((Log{kProfiles}), Posted(1)));
}

// The tab list names a downloads tab as Mac titles its All Downloads list
// (AllDownloadsListView.swift:286), where the page is shown.
TEST_F(DownloadsPagesControllerTest, TheTabListNamesItAllDownloads) {
  Start();
  const std::string tabs = LastTabs(shell_);
  EXPECT_NE(tabs.find("\"title\":\"All Downloads\""), std::string::npos)
      << tabs;
  EXPECT_EQ(tabs.find(kChromiumTitle), std::string::npos) << tabs;
}

// An incognito Phi window shows Chromium's page and its title.
TEST_F(DownloadsPagesControllerTest, AnIncognitoWindowKeepsChromiumsPage) {
  Start(ThreeTabs());
  tabs_.windows[kIncognito] = Tabs(kDownloads);
  const ShellId incognito = framework_.IncognitoBrowser(kIncognito);
  host_.RunTasks();
  controller_.OnOverlayReady(incognito);
  Change(kIncognito, Tabs(kDownloads));
  EXPECT_TRUE(host_.page_panel_log.empty());
  const std::string tabs = LastTabs(incognito);
  EXPECT_NE(tabs.find(kChromiumTitle), std::string::npos) << tabs;
  EXPECT_EQ(tabs.find("All Downloads"), std::string::npos) << tabs;
}

class DownloadsPagesIncognitoSpaceTest
    : public incognito_space_test::IncognitoSpaceTest {
 protected:
  DownloadsPagesIncognitoSpaceTest() {
    host_.next_page_panel = 1;
    host_.show_page_panel_by_rule = true;
  }
};

// An Incognito Space shows Chromium's page and its title.
TEST_F(DownloadsPagesIncognitoSpaceTest, AnIncognitoSpaceKeepsChromiumsPage) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  ASSERT_EQ(PresentedIn(first_), 200);
  host_.page_panel_log.clear();
  const TabsSnapshot downloads = Tabs(kDownloads);
  tabs_.windows[200] = downloads;
  ViewOf view(200, downloads);
  controller_.OnWindowChanged(view.view, WindowChangeReason::kTabs);
  host_.RunTasks();
  EXPECT_TRUE(host_.page_panel_log.empty());
  std::string tabs;
  for (size_t i = host_.posts.size(); i-- > 0;) {
    if (host_.posts[i].shell == first_ &&
        host_.posts[i].json.find("\"tabs\":{") != std::string::npos) {
      tabs = host_.posts[i].json;
      break;
    }
  }
  EXPECT_NE(tabs.find(kChromiumTitle), std::string::npos) << tabs;
  EXPECT_EQ(tabs.find("All Downloads"), std::string::npos) << tabs;
}

}  // namespace
}  // namespace phi_client
