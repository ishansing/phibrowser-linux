// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Change Profile: the
// sidebar menu's submenu, Mac's confirmation, and the change itself: what is
// captured, what is refused, the order of the store write, the request and
// the closes, the Browser replaced in place, the failure paths. Mac:
// AppController+Menu.swift:2672-2688, 2817-2858, 3868-3897; SpaceManager.swift
// 7062-7071, 7118-7278. The controller is driven through its public
// interface, the menus and dialogs answered as the overlay page answers.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/pin_store.h"
#include "client/space_model.h"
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

TabItem Tab(int32_t id, const std::string& url, bool active = false) {
  TabItem tab;
  tab.id = id;
  tab.title = "T" + std::to_string(id);
  tab.url = url;
  tab.active = active;
  return tab;
}

TabsSnapshot TabsOf(std::vector<TabItem> items) {
  TabsSnapshot snapshot;
  snapshot.items = std::move(items);
  return snapshot;
}

constexpr char kTitle[] = "Change Profile to \xE2\x80\x9CWork\xE2\x80\x9D?";
constexpr char kBody[] =
    "This Space's window will be reopened with the new profile and its open "
    "tabs will be reloaded there. Site logins won't carry over. Bookmarks "
    "stay with the Space; pinned tabs will be the new profile's.";

class ChangeProfileTest : public testing::Test {
 protected:
  ChangeProfileTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetProfiles(
        {{"Default", "Person 1", true}, {"Work", "Work", true}});
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100.
  ShellId Start() {
    if (tabs_.windows.count(100) == 0) {
      tabs_.windows[100] = TabsOf({Tab(1, "https://d/", true)});
    }
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return first_;
  }
  // Switches `shell` to `space` and answers the Browser request that causes
  // as `window` with `tabs`.
  void Visit(ShellId shell,
             const char* space,
             int64_t window,
             TabsSnapshot tabs,
             const char* profile = "Default") {
    const size_t before = instances_.requested_profiles.size();
    Select(shell, space);
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    tabs_.windows[window] = std::move(tabs);
    framework_.RequestedBrowser(window, before + 1, profile);
    host_.RunTasks();
  }
  void Select(ShellId shell, const char* space) {
    Page(shell,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
  }
  // A second Phi window (Ctrl+N) showing the Space of the window used last,
  // with `window` as that Space's Browser.
  ShellId SecondWindow(int64_t window) {
    tabs_.windows[window] = TabsOf({Tab(1, "https://second/", true)});
    const ShellId shell = framework_.ChromiumBrowser(window);
    EXPECT_NE(shell, 0);
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  void RightClickArea(ShellId shell) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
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
  size_t Opens(ShellId shell, const char* kind) {
    size_t count = 0;
    for (const FakeOverlayPort::PostCall& post : port_.posts) {
      if (post.shell == shell &&
          post.json.find("\"type\":\"open\"") != std::string::npos &&
          post.json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  static uint32_t IdOf(const std::string& open) { return OverlayId(open); }
  void Choose(ShellId shell, const std::string& item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Press(ShellId shell, const char* button) {
    const std::string open = LastOpen(shell, "dialog");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"button\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"button\":\"" + button + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Escape(ShellId shell) {
    const std::string open = LastOpen(shell, "dialog");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"reason\":\"escape\"}")
                   .c_str());
    host_.RunTasks();
  }
  // The area menu's Change Profile row for `profile`, chosen in `shell`.
  void ChooseProfile(ShellId shell, const char* profile) {
    RightClickArea(shell);
    Choose(shell, std::string("change_profile:") + profile);
  }
  // Menu, dialog and the Change Profile button.
  void ChangeTo(ShellId shell, const char* profile) {
    ChooseProfile(shell, profile);
    Press(shell, "change");
  }
  // s2 shown in the first window as Browser 200 with `tabs`.
  ShellId InS2(TabsSnapshot tabs) {
    const ShellId shell = Start();
    Visit(shell, "s2", 200, std::move(tabs));
    return shell;
  }
  const SpaceInfo* Stored(const char* id) {
    for (const SpaceInfo& space : source_.spaces) {
      if (space.id == id) {
        return &space;
      }
    }
    return nullptr;
  }
  // The tab backend's calls on `window` that start with `verb`.
  std::vector<std::string> CallsOn(int64_t window, const std::string& verb) {
    std::vector<std::string> found;
    const std::string prefix = verb + " " + std::to_string(window);
    for (const std::string& call : tabs_.calls) {
      if (call.rfind(prefix, 0) == 0) {
        found.push_back(call);
      }
    }
    return found;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

// --- The submenu --------------------------------------------------------

// Mac AppController+Menu.swift:2672-2688 (the rows, the Space's own checked);
// the rows of the default Space are disabled (:3888-3892, Windows
// phi_app_menu.cc:536-552).
TEST_F(ChangeProfileTest, TheAreaMenuListsTheProfilesWithTheSpacesOwnChecked) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  RightClickArea(shell);
  const std::string menu = LastOpen(shell, "menu");
  EXPECT_NE(menu.find("\"id\":\"change_profile\""), std::string::npos);
  const size_t own = menu.find("\"id\":\"change_profile:Default\"");
  const size_t work = menu.find("\"id\":\"change_profile:Work\"");
  ASSERT_NE(own, std::string::npos);
  ASSERT_NE(work, std::string::npos);
  EXPECT_LT(own, work);
}

TEST_F(ChangeProfileTest, TheDefaultSpacesRowsAreDisabled) {
  const ShellId shell = Start();
  RightClickArea(shell);
  const std::string menu = LastOpen(shell, "menu");
  EXPECT_NE(
      OverlayMenuRow(menu, "change_profile:Work").find("\"enabled\":false"),
      std::string::npos)
      << menu;
}

// The "..." menu's Spaces submenu has the same rows and they do the same
// (Mac's Spaces menu, AppController+Menu.swift:2555-2563).
TEST_F(ChangeProfileTest, TheAppMenusRowAsksAsTheSidebarMenusDoes) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Page(shell,
       "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
       "\"height\":24}");
  const std::string menu = LastOpen(shell, "menu");
  ASSERT_NE(menu.find("\"id\":\"change_profile:Work\""), std::string::npos);
  Choose(shell, "change_profile:Work");
  const std::string dialog = LastOpen(shell, "dialog");
  ASSERT_FALSE(dialog.empty());
  EXPECT_NE(dialog.find(kTitle), std::string::npos) << dialog;
  Press(shell, "change");
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
}

// --- The confirmation ---------------------------------------------------

// Mac :2832-2858: the title with the name in curly quotes, the body for
// profile-scoped pinned tabs, Change Profile and Cancel.
TEST_F(ChangeProfileTest, AnotherProfileAsksWithMacsWords) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChooseProfile(shell, "Work");
  const std::string dialog = LastOpen(shell, "dialog");
  ASSERT_FALSE(dialog.empty());
  EXPECT_NE(dialog.find(kTitle), std::string::npos) << dialog;
  EXPECT_NE(dialog.find(kBody), std::string::npos) << dialog;
  EXPECT_NE(dialog.find("\"label\":\"Change Profile\""), std::string::npos);
  EXPECT_NE(dialog.find("\"label\":\"Cancel\""), std::string::npos);
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);  // s2's own only.
}

// The body follows the scope the store has when the confirmation opens (Mac
// AppController+Menu.swift:2838-2854); a change afterwards leaves it.
TEST_F(ChangeProfileTest, TheBodyIsTheStoredScopesAtOpening) {
  const std::string reopened =
      "This Space's window will be reopened with the new profile and its open "
      "tabs will be reloaded there. Site logins won't carry over. ";
  const std::pair<PinnedTabScope, std::string> cases[] = {
      {PinnedTabScope::kSpace,
       reopened + "Bookmarks and pinned tabs stay with the Space."},
      {PinnedTabScope::kApp,
       reopened +
           "Bookmarks stay with the Space; pinned tabs remain shared across "
           "the app."},
      {PinnedTabScope::kProfile, kBody},
  };
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  for (const auto& [scope, body] : cases) {
    source_.pins.scope = scope;
    ChooseProfile(shell, "Work");
    EXPECT_NE(LastOpen(shell, "dialog").find(body), std::string::npos)
        << LastOpen(shell, "dialog");
    const std::string open = LastOpen(shell, "dialog");
    controller_.ChangePinScopeForSettings(scope == PinnedTabScope::kApp
                                              ? PinnedTabScope::kSpace
                                              : PinnedTabScope::kApp,
                                          "");
    host_.RunTasks();
    EXPECT_EQ(LastOpen(shell, "dialog"), open);
    Escape(shell);
  }
}

TEST_F(ChangeProfileTest, CancelAndEscapeChangeNothing) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChooseProfile(shell, "Work");
  Press(shell, "cancel");
  ChooseProfile(shell, "Work");
  Escape(shell);
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(Stored("s2")->profile_id, "Default");
}

// --- The refusals: no dialog, nothing changes ----------------------------

// Mac :2824-2828 and SpaceManager.swift:7121-7170. A forged choice is refused
// as much as a disabled row: the menu is not the guard.
TEST_F(ChangeProfileTest, TheDefaultSpaceIsRefusedEvenByAForgedChoice) {
  const ShellId shell = Start();
  ChooseProfile(shell, "Work");
  EXPECT_EQ(Opens(shell, "dialog"), 0u);
  EXPECT_TRUE(source_.profile_changes.empty());
}

TEST_F(ChangeProfileTest, TheSpacesOwnProfileDoesNothing) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChooseProfile(shell, "Default");
  EXPECT_EQ(Opens(shell, "dialog"), 0u);
  EXPECT_TRUE(source_.profile_changes.empty());
}

TEST_F(ChangeProfileTest, AnUnknownProfileIsRefused) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChooseProfile(shell, "Nope");
  EXPECT_EQ(Opens(shell, "dialog"), 0u);
  EXPECT_TRUE(source_.profile_changes.empty());
}

// Mac :3868-3876: an Incognito Space's binding cannot change
// (SpaceManager.swift:147-152, the "space.incognito" prefix).
TEST_F(ChangeProfileTest, AnIncognitoSpaceIsRefused) {
  const ShellId shell = Start();
  // A real one: Ctrl+Alt+N, its Browser arrives.
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0x4E,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyAlt, &handled);
  host_.RunTasks();
  ASSERT_EQ(instances_.incognito_requests, 1);
  tabs_.windows[300] = TabsOf({Tab(1, "https://i/", true)});
  framework_.RequestedBrowser(300, instances_.next_token - 1);
  host_.RunTasks();
  RightClickArea(shell);
  const std::string menu = LastOpen(shell, "menu");
  EXPECT_NE(
      OverlayMenuRow(menu, "change_profile:Work").find("\"enabled\":false"),
      std::string::npos)
      << menu;
  Choose(shell, "change_profile:Work");
  EXPECT_EQ(Opens(shell, "dialog"), 0u);
  EXPECT_TRUE(source_.profile_changes.empty());
}

// The Space the menu was opened for is gone by the time the dialog is
// answered (Mac :7159-7162, unknown Space).
TEST_F(ChangeProfileTest, ASpaceDeletedBeforeTheAnswerIsRefused) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChooseProfile(shell, "Work");
  source_.spaces.erase(source_.spaces.begin() + 1);
  Page(shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s3\"}");
  Press(shell, "change");
  EXPECT_TRUE(source_.profile_changes.empty());
}

// --- Other Phi windows ------------------------------------------------------

// Mac SpaceManager.swift:7239-7278: another window that shows the Space goes
// to the default Space and its old Browser closes once that switch is done;
// the tabs of every window's instance are reopened in the window that keeps
// the Space, the requesting window's first (:7207-7228). Choice: the switch
// waits for the new Browser (Mac switches right after the store write), so a
// Browser that is refused or never comes leaves that window where it is.
TEST_F(ChangeProfileTest, AnotherWindowShowingTheSpaceGoesToTheDefaultSpace) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);  // Shows s2 too.
  ASSERT_NE(second, 0);
  ASSERT_EQ(host_.presented_instance(second), 400);
  std::vector<std::string> closes;
  host_.on_forced_close = [&](int64_t window) {
    closes.push_back(std::to_string(window) + " while the second shows " +
                     std::to_string(host_.presented_instance(second)));
  };
  ChangeTo(shell, "Work");
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
  const uint64_t token = instances_.requested_profiles.size();
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
  // Until the new Browser is there the second window stays as it is.
  EXPECT_EQ(host_.presented_instance(second), 400);
  EXPECT_TRUE(closes.empty());
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  // The first window keeps the Space on the new Browser, with both windows'
  // tabs.
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(CallsOn(201, "open"),
            (std::vector<std::string>{"open 201 https://a/",
                                      "open 201 https://second/"}));
  // The second window went to the default Space by the ordinary switch (its
  // Browser for it is asked for), and only then was its old Browser closed.
  EXPECT_EQ(instances_.requested_profiles.size(), token + 1);
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  EXPECT_NE(host_.presented_instance(second), 400);
  EXPECT_EQ(closes, (std::vector<std::string>{"200 while the second shows 0",
                                              "400 while the second shows 0"}));
  tabs_.windows[402] = TabsOf({Tab(1, "https://d2/", true)});
  framework_.RequestedBrowser(402, token + 1);
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(second), 402);
  // Back on the Space, the second window gets a Browser of the new profile.
  controller_.OnBrowserWindowClosing(400);
  Select(second, "s2");
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
}

// Three windows: the requesting one, one holding the Space hidden, one
// showing it. Every instance's tabs, the requesting window's first, then the
// others' in the order the windows were used (Mac: the key slot's first).
TEST_F(ChangeProfileTest, ThreeWindowsGiveTheirTabsAndOnlyOneKeepsTheSpace) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);  // Shows s2.
  const ShellId third = SecondWindow(500);   // Shows s2, then leaves it.
  ASSERT_NE(third, 0);
  tabs_.windows[500] = TabsOf({Tab(1, "https://third/", true)});
  Visit(third, "default-space", 501, TabsOf({Tab(1, "https://d3/", true)}));
  ChangeTo(shell, "Work");
  const uint64_t token = instances_.requested_profiles.size();
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  EXPECT_EQ(CallsOn(201, "open"),
            (std::vector<std::string>{"open 201 https://a/",
                                      "open 201 https://third/",
                                      "open 201 https://second/"}));
  std::vector<int64_t> closed = host_.forced_closes;
  std::sort(closed.begin(), closed.end());
  EXPECT_EQ(closed, (std::vector<int64_t>{200, 400, 500}));
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(host_.presented_instance(third), 501);  // Not touched.
  EXPECT_NE(host_.presented_instance(second), 400);
}

// The requesting window closes before the new Browser comes: the change
// ends (a Linux choice), the store already names the new profile, so
// another window that shows the Space goes to the default Space and its old
// Browser closes, as when the Browser comes (no window keeps a Browser of the
// old profile for the Space; Mac :7239-7278).
TEST_F(ChangeProfileTest, AnEndedChangeStillMovesTheOtherWindowOff) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  ChangeTo(shell, "Work");
  const size_t requests = instances_.requested_profiles.size();
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  EXPECT_EQ(instances_.requested_profiles.size(), requests + 1);
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  EXPECT_NE(host_.presented_instance(second), 400);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{400}));
}

// Choice: when the Space changed is the one holding the default role (its
// first holder was deleted), the other window goes to the first other Space
// of the list (Mac activates currentDefaultSpaceId, :7268, which would be
// the same Space).
TEST_F(ChangeProfileTest, TheDefaultRolesSpaceSendsTheOtherWindowToTheFirst) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  source_.default_space = "s2";  // The role was handed to s2.
  ChangeTo(shell, "Work");
  const uint64_t token = instances_.requested_profiles.size();
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  EXPECT_EQ(source_.saved.back(), "default-space");
  EXPECT_NE(host_.presented_instance(second), 400);
}

// Choice (as above): the framework refuses the new Browser: the other window
// that shows the Space is not switched and nothing of it is closed.
TEST_F(ChangeProfileTest, ARefusedBrowserLeavesTheOtherWindowAlone) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  const size_t requests = instances_.requested_profiles.size();
  instances_.next_token_fails = true;
  ChangeTo(shell, "Work");
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s2|Work", "s2|Default"}));
  EXPECT_EQ(instances_.requested_profiles.size(), requests + 1);
  EXPECT_EQ(host_.presented_instance(second), 400);
  EXPECT_EQ(host_.presented_instance(shell), 200);
  EXPECT_TRUE(host_.forced_closes.empty());
}

// The other window's switch to the default Space cannot be made (its Browser
// is refused): it keeps showing what it shows and nothing visible is closed
// under the user (Mac :7255-7262).
TEST_F(ChangeProfileTest, AnOtherWindowThatCannotLeaveKeepsItsBrowser) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  ChangeTo(shell, "Work");
  const uint64_t token = instances_.requested_profiles.size();
  instances_.next_token_fails = true;  // The default Space's Browser.
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(host_.presented_instance(second), 400);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
}

// A second request while one is in progress is refused; Mac
// keys its pending reopen by Space (:7229-7235); a Linux choice: one change at
// a time.
TEST_F(ChangeProfileTest, ASecondChangeWhileOneIsInProgressIsRefused) {
  source_.spaces.push_back(StyledSpace("s4"));
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChangeTo(shell, "Work");  // Its Browser has not come.
  ASSERT_EQ(source_.profile_changes.size(), 1u);
  Visit(shell, "s4", 500, TabsOf({Tab(1, "https://four/", true)}));
  ChooseProfile(shell, "Work");
  EXPECT_EQ(Opens(shell, "dialog"), 1u);
  EXPECT_EQ(source_.profile_changes.size(), 1u);
}

// --- The change ---------------------------------------------------------

// Mac SpaceManager.swift:7207-7228: the normal tabs' addresses in their
// order; pinned tabs, empty addresses and new-tab pages are left out (and
// bookmark tabs, which are not normal tabs: BrowserState.swift:1355-1377).
TEST_F(ChangeProfileTest, TheNormalTabsAreReopenedInTheNewBrowserFirstActive) {
  const std::string pin =
      source_.pins.CreatePin("Default", "s2", "https://pinned/", "P");
  source_.bookmarks.Tree("s2").push_back({"B1", "", "Bm", "https://bm/"});
  TabItem pinned = Tab(2, "https://pinned/");
  pinned.tag = pin;
  TabItem bookmark = Tab(4, "https://bm/");
  bookmark.tag = "B1";
  const ShellId shell =
      InS2(TabsOf({Tab(1, "https://one/"), pinned, Tab(3, ""), bookmark,
                   Tab(5, "chrome://newtab/", true), Tab(6, "https://two/")}));
  ChangeTo(shell, "Work");
  ASSERT_EQ(instances_.requested_profiles.back(), "Work");
  const uint64_t token = instances_.requested_profiles.size();
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  tabs_.calls.clear();
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  // Opened in order, the first made the active one, the blank tab the new
  // Browser came with closed (Mac seeds none when tabs are replayed,
  // SpaceManager.swift:10960-10969, focusAfterCreate for the first).
  const std::vector<std::string> opens = CallsOn(201, "open");
  EXPECT_EQ(opens, (std::vector<std::string>{"open 201 https://one/",
                                             "open 201 https://two/"}));
  EXPECT_EQ(CallsOn(201, "activate"),
            (std::vector<std::string>{"activate 201 9000"}));
  EXPECT_EQ(CallsOn(201, "close"), (std::vector<std::string>{"close 201 70"}));
}

// Mac :7239-7278, respawnWindow (:13463-13486): the window keeps the Space;
// the new profile's Browser takes the old one's place, which then closes.
TEST_F(ChangeProfileTest, TheNewBrowserReplacesTheOldInPlace) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const size_t saved = source_.saved.size();
  ChangeTo(shell, "Work");
  EXPECT_EQ(Stored("s2")->profile_id, "Work");
  EXPECT_TRUE(host_.forced_closes.empty());  // The old one stays until then.
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  // The Space stays the one shown: no other Space was selected.
  EXPECT_EQ(source_.saved.size(), saved);
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  EXPECT_TRUE(host_.closes.empty());  // The window stays.
  EXPECT_EQ(host_.presented_instance(shell), 201);
}

// The order (Mac changeProfile, :7062-7071: prepare, the store write, the
// new Browser): the store is written before the Browser is asked for. A
// hidden instance in another Phi window closes when the new Browser is there,
// with the replaced one (Choice: Mac closes it at once, :7246-7277; here a
// Browser that never comes loses none of its tabs).
TEST_F(ChangeProfileTest,
       TheStoreIsWrittenThenTheBrowserAskedThenOthersClosed) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  ASSERT_NE(second, 0);
  // The second window leaves s2 for default-space: s2's Browser 400 stays
  // there, hidden.
  Visit(second, "default-space", 401, TabsOf({Tab(1, "https://d2/", true)}));
  tabs_.windows[400] = TabsOf({Tab(9, "https://hidden/", true)});
  std::vector<std::string> order;
  host_.on_forced_close = [&](int64_t window) {
    order.push_back("close " + std::to_string(window) + " after store " +
                    std::to_string(source_.profile_changes.size()) +
                    " requests " +
                    std::to_string(instances_.requested_profiles.size()));
  };
  const size_t requests = instances_.requested_profiles.size();
  ChangeTo(shell, "Work");
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
  ASSERT_EQ(instances_.requested_profiles.size(), requests + 1);
  EXPECT_TRUE(order.empty());
  // The hidden one's tabs are reopened too, after the presented one's (Mac
  // captures every slot's controller, :7213-7227).
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, requests + 1, "Work");
  host_.RunTasks();
  EXPECT_EQ(CallsOn(201, "open"),
            (std::vector<std::string>{"open 201 https://a/",
                                      "open 201 https://hidden/"}));
  const std::string after =
      " after store 1 requests " + std::to_string(requests + 1);
  EXPECT_EQ(order, (std::vector<std::string>{"close 200" + after,
                                             "close 400" + after}));
  // The second window no longer counts Browser 400 as s2's: a switch there
  // asks for a Browser of the new profile.
  Select(second, "s2");
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
}

// The seed tab may be Phi's new-tab page too (Mac String.isNTP,
// Tab.swift:1191-1193).
TEST_F(ChangeProfileTest, APhiNewTabSeedGoesToo) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChangeTo(shell, "Work");
  tabs_.windows[201] = TabsOf({Tab(70, "phi://newtab/", true)});
  tabs_.calls.clear();
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(CallsOn(201, "close"), (std::vector<std::string>{"close 201 70"}));
}

// Choice: the window of a change closes before its Browser comes; the change
// is over (its request was the window's, ForgetWindow drops it), and another
// can be made.
TEST_F(ChangeProfileTest, AWindowClosedDuringAChangeEndsIt) {
  source_.spaces.push_back(StyledSpace("s4"));
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  Visit(second, "default-space", 401, TabsOf({Tab(1, "https://d2/", true)}));
  ChangeTo(shell, "Work");
  ASSERT_EQ(source_.profile_changes.size(), 1u);
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  Visit(second, "s4", 500, TabsOf({Tab(1, "https://four/", true)}));
  ChooseProfile(second, "Work");
  EXPECT_EQ(Opens(second, "dialog"), 1u);
}

// The Space strip's hover card and the Profiles pane's Space counts follow
// at once (Mac republishes the Spaces on the store write,
// SpaceManager.swift:8986-9000): the spaces slice names the new profile
// right after the store write.
TEST_F(ChangeProfileTest, TheSpacesSliceNamesTheNewProfileAtOnce) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const size_t posts = host_.posts.size();
  ChangeTo(shell, "Work");
  bool named = false;
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    const std::string& json = host_.posts[i].json;
    named =
        named || (json.find("\"profile_id\":\"Work\"") != std::string::npos &&
                  json.find("\"id\":\"s2\"") != std::string::npos);
  }
  EXPECT_TRUE(named);
}

// --- What fails -----------------------------------------------------------

// The framework refuses the new profile's Browser: the binding goes back and
// the old Browser, with its tabs, stays shown (the least bad: nothing lost).
// A Linux choice (no Mac counterpart: its spawn cannot be
// refused at this point).
TEST_F(ChangeProfileTest, ARefusedBrowserPutsTheBindingBackAndKeepsTheTabs) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  Visit(second, "default-space", 401, TabsOf({Tab(1, "https://d2/", true)}));
  instances_.next_token_fails = true;
  ChangeTo(shell, "Work");
  EXPECT_EQ(source_.profile_changes,
            (std::vector<std::string>{"s2|Work", "s2|Default"}));
  EXPECT_EQ(Stored("s2")->profile_id, "Default");
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(host_.presented_instance(shell), 200);
  // And a later change can be made.
  instances_.next_token_fails = false;
  ChangeTo(shell, "Work");
  EXPECT_EQ(source_.profile_changes.size(), 3u);
}

// Choice: a store write that fails stops the change before anything else
// (Mac only logs a failed write, LocalStore+Space.swift:209-211, and goes on).
TEST_F(ChangeProfileTest, AStoreThatRefusesChangesNothingElse) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  source_.store_refuses = true;
  const size_t requests = instances_.requested_profiles.size();
  ChangeTo(shell, "Work");
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(host_.presented_instance(shell), 200);
}

// The user left the Space before the new Browser came: it still takes the
// old one's place (hidden), the old one closes, the tabs are reopened.
// Choice: Mac closes the leftover window and replays the tabs on the next
// activation instead (:13470-13478, :8397-8401).
TEST_F(ChangeProfileTest, TheNewBrowserTakesThePlaceAlsoWhenTheSpaceWasLeft) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChangeTo(shell, "Work");
  Select(shell, "default-space");
  EXPECT_EQ(host_.presented_instance(shell), 100);
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 100);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_EQ(CallsOn(201, "open"),
            (std::vector<std::string>{"open 201 https://a/"}));
  controller_.OnBrowserWindowClosing(200);
  Select(shell, "s2");
  EXPECT_EQ(host_.presented_instance(shell), 201);
}

// --- From the settings window's Spaces pane ---------------------------------

// Mac SpacesSettingsView.swift:832-835 and prepareProfileChange
// (SpaceManager.swift:7236-7283): the literal default Space, an unknown Space
// (here also an Incognito or agent Space: only a stored Space is listed in
// the pane), the profile it has, an unknown profile. Nothing is written,
// asked for or closed.
TEST_F(ChangeProfileTest, TheSettingsChangeRefusesWhatTheStripRefuses) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");  // s2's Browser 200 stays, hidden.
  const size_t requests = instances_.requested_profiles.size();
  controller_.ChangeSpaceProfileForSettings("default-space", "Work");
  controller_.ChangeSpaceProfileForSettings("space.incognito.1", "Work");
  controller_.ChangeSpaceProfileForSettings("agentspace-1", "Work");
  controller_.ChangeSpaceProfileForSettings("no-such-space", "Work");
  controller_.ChangeSpaceProfileForSettings("", "Work");
  controller_.ChangeSpaceProfileForSettings("s2", "Default");
  controller_.ChangeSpaceProfileForSettings("s2", "Nope");
  controller_.ChangeSpaceProfileForSettings("s2", "");
  host_.RunTasks();
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(Stored("s2")->profile_id, "Default");
}

// A real Incognito Space is refused by the settings
// change as by the strip's (Mac AppController+Menu.swift:3868-3876).
TEST_F(ChangeProfileTest, TheSettingsChangeRefusesARealIncognitoSpace) {
  const ShellId shell = Start();
  bool handled = false;
  controller_.OnShellKey(
      shell, 100, 0x4E,
      phi_framework::kShellKeyCtrl | phi_framework::kShellKeyAlt, &handled);
  host_.RunTasks();
  ASSERT_EQ(instances_.incognito_requests, 1);
  tabs_.windows[300] = TabsOf({Tab(1, "https://i/", true)});
  framework_.RequestedBrowser(300, instances_.next_token - 1);
  host_.RunTasks();
  // Its id (SpaceModel::AddIncognitoSpace: "space.incognito.<serial>").
  controller_.ChangeSpaceProfileForSettings("space.incognito.1", "Work");
  host_.RunTasks();
  EXPECT_TRUE(source_.profile_changes.empty());
}

// A Browser of the Space is still coming (asked for by a switch): refused,
// as by the strip.
TEST_F(ChangeProfileTest, TheSettingsChangeRefusesWhileABrowserIsComing) {
  const ShellId shell = Start();
  const size_t requests = instances_.requested_profiles.size();
  Select(shell, "s2");  // Its Browser is asked for, not answered.
  ASSERT_EQ(instances_.requested_profiles.size(), requests + 1);
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  EXPECT_TRUE(source_.profile_changes.empty());
  EXPECT_EQ(instances_.requested_profiles.size(), requests + 1);
}

// One change at a time (the client refuses what
// ChangeProfileRefusal refuses, "a change under way"; a Linux
// choice): a strip change whose Browser has not come refuses a
// settings change of another Space.
TEST_F(ChangeProfileTest, TheSettingsChangeRefusesWhileAChangeIsUnderWay) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  ChangeTo(shell, "Work");  // Its Browser has not come.
  ASSERT_EQ(source_.profile_changes.size(), 1u);
  controller_.ChangeSpaceProfileForSettings("s3", "Default");
  host_.RunTasks();
  EXPECT_EQ(source_.profile_changes.size(), 1u);
}

// Case (c): no Browser of the Space anywhere. Only the store changes (Mac
// prepareProfileChange queues nothing without a URL or a respawn slot,
// :7343-7349); the state names the new profile at once.
TEST_F(ChangeProfileTest, TheSettingsChangeOfASpaceWithNoBrowserIsTheStore) {
  const ShellId shell = Start();
  const size_t requests = instances_.requested_profiles.size();
  const size_t posts = host_.posts.size();
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
  EXPECT_EQ(Stored("s2")->profile_id, "Work");
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(host_.presented_instance(shell), 100);
  bool named = false;
  for (size_t i = posts; i < host_.posts.size(); ++i) {
    const std::string& json = host_.posts[i].json;
    named =
        named || (json.find("\"profile_id\":\"Work\"") != std::string::npos &&
                  json.find("\"id\":\"s2\"") != std::string::npos);
  }
  EXPECT_TRUE(named);
  // Shown next, the Space gets a Browser of the new profile, with no tab
  // replayed into it.
  Select(shell, "s2");
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_TRUE(CallsOn(201, "open").empty());
}

// Case (a): a Phi window shows the Space's Browser. The strip's change, from
// the most recently used window that shows it (Mac: the key slot first,
// SpaceManager.swift:7327-7335): the new Browser takes that window's place,
// the other window that shows the Space goes to the default Space, the
// tabs of both are reopened, the starting window's first.
TEST_F(ChangeProfileTest, TheSettingsChangeStartsInTheLastUsedWindowShowingIt) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);  // Shows s2, used last.
  ASSERT_EQ(host_.presented_instance(second), 400);
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
  const uint64_t token = instances_.requested_profiles.size();
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[401] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(401, token, "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(second), 401);
  EXPECT_EQ(CallsOn(401, "open"),
            (std::vector<std::string>{"open 401 https://second/",
                                      "open 401 https://a/"}));
  // The first window went back to default-space, whose Browser 100 it has.
  EXPECT_EQ(host_.presented_instance(shell), 100);
}

// Case (a) when the window used last only holds the Space hidden: the change
// starts in the older window that shows it (Mac: the first slot whose active
// Space it is, SpaceManager.swift:7333-7335); the hidden Browser closes with
// the old one and its tabs come along (the strip's change unchanged).
TEST_F(ChangeProfileTest, TheSettingsChangeSkipsAWindowThatOnlyHoldsTheSpace) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  const ShellId second = SecondWindow(400);
  Visit(second, "default-space", 401, TabsOf({Tab(1, "https://d2/", true)}));
  tabs_.windows[400] = TabsOf({Tab(9, "https://hidden/", true)});
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  const uint64_t token = instances_.requested_profiles.size();
  ASSERT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, token, "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(host_.presented_instance(second), 401);
  EXPECT_EQ(CallsOn(201, "open"),
            (std::vector<std::string>{"open 201 https://a/",
                                      "open 201 https://hidden/"}));
  std::vector<int64_t> closed = host_.forced_closes;
  std::sort(closed.begin(), closed.end());
  EXPECT_EQ(closed, (std::vector<int64_t>{200, 400}));
}

// Case (b): no window shows the Space but windows hold hidden Browsers of
// it. Their normal tabs are taken (the window used last first), the store
// changes, the hidden Browsers close, nothing is asked for; the tabs wait
// for the next Browser of the Space in the new profile, which gets them
// once (Mac prepareProfileChange :7327-7349 with no respawn slot,
// finishProfileChange :7354-7389, consumePendingProfileChangeReopenURLs
// :8506-8516).
TEST_F(ChangeProfileTest, TheSettingsChangeOfAHiddenSpaceReopensItsTabsLater) {
  const ShellId shell =
      InS2(TabsOf({Tab(1, "https://a/"), Tab(2, "chrome://newtab/", true),
                   Tab(3, "https://b/")}));
  const ShellId second = SecondWindow(400);  // s2 there too, then left.
  Visit(second, "default-space", 401, TabsOf({Tab(1, "https://d2/", true)}));
  tabs_.windows[400] = TabsOf({Tab(9, "https://hidden/", true)});
  Select(shell, "s3");
  tabs_.windows[300] = TabsOf({Tab(1, "https://three/", true)});
  framework_.RequestedBrowser(300, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  ASSERT_EQ(host_.presented_instance(shell), 300);
  const size_t requests = instances_.requested_profiles.size();
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  EXPECT_EQ(source_.profile_changes, (std::vector<std::string>{"s2|Work"}));
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  std::vector<int64_t> closed = host_.forced_closes;
  std::sort(closed.begin(), closed.end());
  EXPECT_EQ(closed, (std::vector<int64_t>{200, 400}));
  EXPECT_EQ(host_.presented_instance(shell), 300);
  EXPECT_EQ(host_.presented_instance(second), 401);
  controller_.OnBrowserWindowClosing(200);
  controller_.OnBrowserWindowClosing(400);
  host_.RunTasks();
  // Shown again in the first window: a Browser of the new profile, which
  // gets the tabs in order, the first active, its own blank tab closed.
  Select(shell, "s2");
  ASSERT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 201);
  EXPECT_EQ(
      CallsOn(201, "open"),
      (std::vector<std::string>{"open 201 https://hidden/",
                                "open 201 https://a/", "open 201 https://b/"}));
  EXPECT_EQ(CallsOn(201, "activate"),
            (std::vector<std::string>{"activate 201 9000"}));
  EXPECT_EQ(CallsOn(201, "close"), (std::vector<std::string>{"close 201 70"}));
  // Once: the second window's Browser of the Space gets none of them.
  Select(second, "s2");
  ASSERT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[402] = TabsOf({Tab(71, "chrome://newtab/", true)});
  framework_.RequestedBrowser(402, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(second), 402);
  EXPECT_TRUE(CallsOn(402, "open").empty());
}

// The waiting tabs go only to a Browser of the new profile (Mac :8512-8513);
// a Browser of another profile leaves them waiting for the next one.
TEST_F(ChangeProfileTest, TheWaitingTabsSkipABrowserOfAnotherProfile) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  ASSERT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  Select(shell, "s2");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Default");
  host_.RunTasks();
  EXPECT_TRUE(CallsOn(201, "open").empty());
  // That Browser goes; the next one, of the new profile, gets the tabs.
  Select(shell, "default-space");
  controller_.OnBrowserWindowClosing(201);
  host_.RunTasks();
  Select(shell, "s2");
  tabs_.windows[202] = TabsOf({Tab(72, "chrome://newtab/", true)});
  framework_.RequestedBrowser(202, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(CallsOn(202, "open"),
            (std::vector<std::string>{"open 202 https://a/"}));
}

// A later change of the Space with a window showing it replaces what waited
// (Mac overwrites the Space's pending reopen, SpaceManager.swift:7343-7349):
// the old tabs are not replayed after a change back.
TEST_F(ChangeProfileTest, AStripChangeDropsTheTabsThatWaited) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");
  controller_.ChangeSpaceProfileForSettings("s2", "Work");  // a/ waits.
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(200);
  // A Browser of another profile shows the Space and takes nothing.
  Select(shell, "s2");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Default");
  host_.RunTasks();
  ASSERT_TRUE(CallsOn(201, "open").empty());
  // The strip's change to Default, then back to Work from the pane while
  // hidden: no tab is left to wait, so nothing is replayed.
  ChangeTo(shell, "Default");
  tabs_.windows[202] = TabsOf({Tab(71, "chrome://newtab/", true)});
  framework_.RequestedBrowser(202, instances_.requested_profiles.size(),
                              "Default");
  host_.RunTasks();
  ASSERT_EQ(host_.presented_instance(shell), 202);
  Select(shell, "default-space");
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(201);
  controller_.OnBrowserWindowClosing(202);
  Select(shell, "s2");
  tabs_.windows[203] = TabsOf({Tab(72, "chrome://newtab/", true)});
  framework_.RequestedBrowser(203, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 203);
  EXPECT_TRUE(CallsOn(203, "open").empty());
}

// A strip change that is refused (the framework gives no Browser) leaves
// everything as it was, the tabs that waited for the Space included.
TEST_F(ChangeProfileTest, ARefusedStripChangeKeepsTheTabsThatWaited) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");
  controller_.ChangeSpaceProfileForSettings("s2", "Work");  // a/ waits.
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(200);
  Select(shell, "s2");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Default");  // Takes nothing (another profile).
  host_.RunTasks();
  instances_.next_token_fails = true;
  ChangeTo(shell, "Default");  // Refused: the store goes back to Work.
  instances_.next_token_fails = false;
  ASSERT_EQ(Stored("s2")->profile_id, "Work");
  Select(shell, "default-space");
  controller_.OnBrowserWindowClosing(201);
  host_.RunTasks();
  Select(shell, "s2");
  ASSERT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[202] = TabsOf({Tab(72, "chrome://newtab/", true)});
  // The refused request took no token: the last one given is this one's.
  framework_.RequestedBrowser(202, instances_.next_token - 1, "Work");
  host_.RunTasks();
  EXPECT_EQ(host_.presented_instance(shell), 202);
  EXPECT_EQ(CallsOn(202, "open"),
            (std::vector<std::string>{"open 202 https://a/"}));
}

// The Browser that was to get the waiting tabs goes before they are opened
// in it: they wait for the next one (no tab is lost).
TEST_F(ChangeProfileTest, TheWaitingTabsOutliveABrowserThatWentAtOnce) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(200);
  host_.RunTasks();
  Select(shell, "s2");
  tabs_.windows[201] = TabsOf({Tab(70, "chrome://newtab/", true)});
  framework_.RequestedBrowser(201, instances_.requested_profiles.size(),
                              "Work");
  // Away and the Browser gone, before the posted task runs (no RunTasks).
  controller_.OnShellPageMessage(
      shell, R"({"v":1,"type":"space_select","space_id":"default-space"})");
  controller_.OnBrowserWindowClosing(201);
  host_.RunTasks();
  EXPECT_TRUE(CallsOn(201, "open").empty());
  Select(shell, "s2");
  tabs_.windows[202] = TabsOf({Tab(72, "chrome://newtab/", true)});
  framework_.RequestedBrowser(202, instances_.requested_profiles.size(),
                              "Work");
  host_.RunTasks();
  EXPECT_EQ(CallsOn(202, "open"),
            (std::vector<std::string>{"open 202 https://a/"}));
}

// Choice (as the strip's, AStoreThatRefusesChangesNothingElse; Mac only logs
// a failed write, LocalStore+Space.swift:209-211): a store that refuses the
// settings change of a hidden Space stops it before anything else: no
// Browser closes, no tab waits.
TEST_F(ChangeProfileTest, AStoreThatRefusesTheSettingsChangeClosesNothing) {
  const ShellId shell = InS2(TabsOf({Tab(1, "https://a/", true)}));
  Select(shell, "default-space");
  source_.store_refuses = true;
  controller_.ChangeSpaceProfileForSettings("s2", "Work");
  host_.RunTasks();
  EXPECT_TRUE(host_.forced_closes.empty());
  Select(shell, "s2");
  EXPECT_EQ(host_.presented_instance(shell), 200);  // Its old Browser.
}

}  // namespace
}  // namespace phi_client
