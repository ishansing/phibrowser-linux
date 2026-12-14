// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which question each surface asks of a Phi window: "does it take part in
// Spaces", "does what it shows keep profile data" or "does it show the
// profile's pinned tabs and bookmarks" (client/window_answers.h; Mac
// BrowserState.swift:631-649, :899-907). These tests pretend a window whose
// answers differ (LinuxShellController::SetAnswersForTest) and check that a
// surface follows the question it means and not the other. The answers per
// surface are Mac's (the line is at each test). What is checked is the
// question, not a behaviour of a kind of window.

#include <cstddef>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/window_answers.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

// Takes part in Spaces, keeps nothing (what an Incognito Space's window will
// answer on Mac: isIncognito and isIncognitoSpace both true).
WindowAnswers SpacesWithoutData(Presents /*presents*/) {
  return {.takes_part_in_spaces = true,
          .keeps_profile_data = false,
          .shows_pins_and_bookmarks = false};
}

// Keeps profile data, takes no part in Spaces (on Mac a Kiosk window's first
// half; here only the other half of the pair).
WindowAnswers DataWithoutSpaces(Presents /*presents*/) {
  return {.takes_part_in_spaces = false, .keeps_profile_data = true};
}

// Takes part in Spaces and keeps profile data, shows no pinned tabs and no
// bookmarks (Mac: an agent Space, isIsolated but not isIncognito,
// BrowserState.swift:899-907).
WindowAnswers DataWithoutPins(Presents /*presents*/) {
  return {.takes_part_in_spaces = true,
          .keeps_profile_data = true,
          .shows_pins_and_bookmarks = false};
}

PinRecord Pin(const char* guid, const char* url) {
  PinRecord record;
  record.guid = guid;
  record.url = url;
  record.title = "Saved";
  return record;
}

class WindowAnswersControllerTest : public testing::Test {
 protected:
  WindowAnswersControllerTest() : controller_(&host_, &NoResource, 10, 21) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    source_.pins.records = {Pin("A", "https://a/")};
    controller_.SetSpaces(&source_, &instances_);
    ProfileInfo profile;
    profile.id = "Default";
    profile.name = "Your Phi";
    controller_.SetProfiles({profile});
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  // A normal Phi window showing default-space with Browser 100, its overlay
  // page loaded; every window is answered by `answers`.
  ShellId Start(WindowAnswers (*answers)(Presents)) {
    controller_.SetAnswersForTest(answers);
    tabs_.windows[100] = ThreeTabs();
    host_.visited_json[100] =
        "[{\"url\":\"https://seen/\",\"title\":\"Seen page\","
        "\"visitTime\":1764000000000}]";
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  bool AnyPostHas(ShellId shell, const std::string& needle) {
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        return true;
      }
    }
    return false;
  }
  // The last "open" of a menu the overlay was told of for `shell`.
  std::string LastMenu(ShellId shell) {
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
  std::string AppMenu(ShellId shell) {
    Page(shell,
         "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
         "\"height\":24}");
    return LastMenu(shell);
  }
  std::string TabMenu(ShellId shell) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":1,\"x\":30,\"y\":40}");
    return LastMenu(shell);
  }
  std::string AreaMenu(ShellId shell) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
    return LastMenu(shell);
  }
  static bool HasItem(const std::string& menu, const char* id) {
    return menu.find(std::string("\"id\":\"") + id + "\"") != std::string::npos;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

constexpr char kSpaceCreate[] =
    "{\"v\":1,\"type\":\"space_create\",\"name\":\"X\",\"icon\":\"\","
    "\"theme\":\"mint\",\"color\":\"#112233\",\"profile\":\"Default\"}";

// HandleAction: the page's Space requests follow "takes part in Spaces", its
// pinned and bookmark requests "keeps profile data" (Mac: the strip needs
// participatesInSpaces, SidebarViewController.swift:487).
TEST_F(WindowAnswersControllerTest, ThePagesSpaceRequestsFollowTakingPart) {
  const ShellId shell = Start(&SpacesWithoutData);
  Page(shell, kSpaceCreate);
  EXPECT_EQ(source_.created.size(), 1U);
}

TEST_F(WindowAnswersControllerTest, ThePagesSpaceRequestsAreRefusedWithoutIt) {
  const ShellId shell = Start(&DataWithoutSpaces);
  Page(shell, kSpaceCreate);
  EXPECT_TRUE(source_.created.empty());
}

// The menus: the Space rows follow "takes part in Spaces" (Mac
// TabAreaContextMenuHelper.swift:122-129, AppController+Menu.swift:2125-2133),
// the pin, bookmark, Move to Space and history rows "keeps profile data"
// (Tab+Sidebar.swift:72-77, :915-920; TabAreaContextMenuHelper.swift:31-33;
// AppController+Menu.swift:1160, :1261; history_menu_bridge.mm:736-764).
TEST_F(WindowAnswersControllerTest, AWindowInSpacesKeepingNothingHasSpaceRows) {
  const ShellId shell = Start(&SpacesWithoutData);
  const std::string app = AppMenu(shell);
  ASSERT_FALSE(app.empty());
  EXPECT_TRUE(HasItem(app, "app_spaces"));
  EXPECT_TRUE(HasItem(app, "space:s2"));
  for (const char* id : {"app_bookmark_tab", "app_history_visited",
                         "app_history_closed", "app_show_history"}) {
    EXPECT_FALSE(HasItem(app, id)) << id;
  }
  EXPECT_EQ(app.find("Seen page"), std::string::npos);
  const std::string tab = TabMenu(shell);
  ASSERT_FALSE(tab.empty());
  for (const char* id :
       {"pin", "add_bookmark", "add_to_folder", "move_to_space"}) {
    EXPECT_FALSE(HasItem(tab, id)) << id;
  }
  const std::string area = AreaMenu(shell);
  ASSERT_FALSE(area.empty());
  EXPECT_TRUE(HasItem(area, "new_space"));
  EXPECT_TRUE(HasItem(area, "delete_space"));
  EXPECT_FALSE(HasItem(area, "new_folder"));
}

TEST_F(WindowAnswersControllerTest,
       AWindowKeepingDataOutsideSpacesHasDataRows) {
  const ShellId shell = Start(&DataWithoutSpaces);
  const std::string app = AppMenu(shell);
  ASSERT_FALSE(app.empty());
  EXPECT_FALSE(HasItem(app, "app_spaces"));
  EXPECT_FALSE(HasItem(app, "space:s2"));
  for (const char* id :
       {"app_bookmark_tab", "app_history_visited", "app_show_history"}) {
    EXPECT_TRUE(HasItem(app, id)) << id;
  }
  EXPECT_NE(app.find("Seen page"), std::string::npos);
  const std::string tab = TabMenu(shell);
  ASSERT_FALSE(tab.empty());
  for (const char* id : {"pin", "add_bookmark", "move_to_space"}) {
    EXPECT_TRUE(HasItem(tab, id)) << id;
  }
  const std::string area = AreaMenu(shell);
  ASSERT_FALSE(area.empty());
  for (const char* id : {"new_space", "rename_space", "edit_theme",
                         "change_profile", "delete_space"}) {
    EXPECT_FALSE(HasItem(area, id)) << id;
  }
  EXPECT_TRUE(HasItem(area, "new_folder"));
}

// The tab list's pinned records follow "keeps profile data", the Space list
// "takes part in Spaces" (Mac BrowserState.swift:1047, the pinned tabs of an
// off-the-record window; SidebarViewController.swift:487, the strip).
TEST_F(WindowAnswersControllerTest, AWindowInSpacesKeepingNothingGetsNoPins) {
  const ShellId shell = Start(&SpacesWithoutData);
  EXPECT_FALSE(AnyPostHas(shell, "\"guid\":\"A\""));
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_TRUE(AnyPostHas(shell, "\"id\":\"s2\""));
}

TEST_F(WindowAnswersControllerTest, AWindowKeepingDataOutsideSpacesGetsPins) {
  const ShellId shell = Start(&DataWithoutSpaces);
  EXPECT_TRUE(AnyPostHas(shell, "\"guid\":\"A\""));
  EXPECT_FALSE(AnyPostHas(shell, "\"id\":\"s2\""));
}

// The history rows and Move to Space follow "keeps profile data", the pinned
// grid "shows pinned tabs and bookmarks" (Mac history_menu_bridge.mm:755-762,
// Tab+Sidebar.swift:917-918 ask isIncognito; BrowserState.swift:899-907
// isIsolated). The pin and bookmark rows follow the third answer too
// (Mac asks isIncognito there).
TEST_F(WindowAnswersControllerTest, AWindowKeepingDataWithoutPinsHasHistory) {
  const ShellId shell = Start(&DataWithoutPins);
  EXPECT_FALSE(AnyPostHas(shell, "\"guid\":\"A\""));
  EXPECT_TRUE(source_.pins.calls.empty());
  const std::string app = AppMenu(shell);
  ASSERT_FALSE(app.empty());
  for (const char* id : {"app_history_visited", "app_show_history"}) {
    EXPECT_TRUE(HasItem(app, id)) << id;
  }
  EXPECT_NE(app.find("Seen page"), std::string::npos);
  EXPECT_FALSE(HasItem(app, "app_bookmark_tab"));
  const std::string tab = TabMenu(shell);
  ASSERT_FALSE(tab.empty());
  EXPECT_TRUE(HasItem(tab, "move_to_space"));
  for (const char* id : {"pin", "add_bookmark", "add_to_folder"}) {
    EXPECT_FALSE(HasItem(tab, id)) << id;
  }
  EXPECT_FALSE(HasItem(AreaMenu(shell), "new_folder"));
}

}  // namespace
}  // namespace phi_client
