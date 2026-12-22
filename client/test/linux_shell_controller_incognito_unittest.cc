// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The incognito Phi window. A standalone Incognito Browser
// (shell header rule 50: OnBrowserCreating says so) gets a Phi window of its
// own that belongs to no Space (Mac
// PhiChromiumCoordinator.swift:2847-2851 "orthogonal to Spaces"). Driven
// through the controller's public interface with the fake framework.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kShift = phi_framework::kShellKeyShift;
constexpr int32_t kVkD = 0x44;
constexpr int32_t kVkN = 0x4E;
constexpr int32_t kVk2 = 0x32;
constexpr int32_t kVkT = 0x54;
// chrome/app/chrome_command_ids.h.
constexpr int kNewWindowIdc = 34000;
constexpr int kNewIncognitoWindowIdc = 34001;
constexpr int kRestoreTabIdc = 34028;

TabsSnapshot OneTab(const char* title, const char* url) {
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 1;
  tab.title = title;
  tab.url = url;
  tab.active = true;
  snapshot.items.push_back(tab);
  return snapshot;
}

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class IncognitoWindowTest : public testing::Test {
 protected:
  IncognitoWindowTest() : controller_(&host_, &NoResource, 10, 21) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetAccessGate(&gate_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first Phi window, showing default-space with Browser 100.
  ShellId Start() {
    tabs_.windows[100] = OneTab("Home", "https://home/");
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    controller_.OnShellPageReady(first_);
    host_.RunTasks();
    return first_;
  }
  // A standalone Incognito Browser (Ctrl+Shift+N, "Open link in incognito
  // window"): Chromium's own, kind kUser, its profile basename "Default"
  // (the primary off-the-record profile's basename is its parent's).
  ShellId Incognito(int64_t window) {
    tabs_.windows[window] = OneTab("New Incognito Tab", "chrome://newtab/");
    const ShellId shell = framework_.IncognitoBrowser(window);
    host_.RunTasks();
    if (shell != 0) {
      controller_.OnShellPageReady(shell);
      host_.RunTasks();
    }
    return shell;
  }
  // The first window and an incognito one; then the first closes: only the
  // incognito window is open, and it is the one used last.
  ShellId OnlyIncognitoOpen() {
    Start();
    const ShellId incognito = Incognito(300);
    controller_.OnShellClosed(first_);
    controller_.OnShellActivated(incognito);
    host_.RunTasks();
    return incognito;
  }
  void Key(ShellId shell, int64_t window, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, window, vk, modifiers, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  // The page's press on the "..." button (a 24-square box), as the page
  // sends it.
  void OpenAppMenu(ShellId shell) {
    Page(shell,
         "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
         "\"height\":24}");
  }
  // Every post to `shell`'s page.
  std::vector<std::string> PostsTo(ShellId shell) {
    std::vector<std::string> found;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell) {
        found.push_back(post.json);
      }
    }
    return found;
  }
  bool AnyPostHas(ShellId shell, const std::string& needle) {
    for (const std::string& json : PostsTo(shell)) {
      if (json.find(needle) != std::string::npos) {
        return true;
      }
    }
    return false;
  }
  // The window the last PresentInstance in `shell` named.
  int64_t PresentedIn(ShellId shell) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].shell == shell) {
        return host_.presents[i].window;
      }
    }
    return 0;
  }
  bool Bound(int64_t window) {
    for (const auto& [id, space] : instances_.bound) {
      if (id == window) {
        return true;
      }
    }
    return false;
  }
  size_t Calls(const std::string& call) {
    size_t count = 0;
    for (const std::string& made : commands_.calls) {
      count += made == call ? 1 : 0;
    }
    return count;
  }
  // Chooses `item` in the menu last opened in `shell`'s overlay.
  void ChooseIn(ShellId shell, const char* item) {
    const std::string open = LastMenu(shell);
    ASSERT_FALSE(open.empty());
    const std::string id = std::to_string(OverlayId(open));
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + id + ",\"item\":\"" +
                item + "\"}")
                   .c_str());
    host_.RunTasks();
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
  static bool HasItem(const std::string& menu, const char* id) {
    return menu.find(std::string("\"id\":\"") + id + "\"") != std::string::npos;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  FakeGate gate_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

TEST_F(IncognitoWindowTest, AnIncognitoBrowserGetsANewPhiWindowOfItsOwn) {
  Start();
  const ShellId incognito = Incognito(300);
  ASSERT_NE(incognito, 0);
  EXPECT_NE(incognito, first_);
  EXPECT_EQ(host_.create_calls, 2);
  // Shown and given the keyboard, as a window the user just asked for, and
  // the Browser presented in it.
  ASSERT_EQ(host_.shows.size(), 2u);
  EXPECT_EQ(host_.shows[1], incognito);
  EXPECT_TRUE(host_.last_activate);
  EXPECT_EQ(PresentedIn(incognito), 300);
  // On a first visit the page gets the keyboard, as in a normal window.
  EXPECT_NE(
      std::find(host_.focus_log.begin(), host_.focus_log.end(), "instance"),
      host_.focus_log.end());
}

TEST_F(IncognitoWindowTest, ItBelongsToNoSpaceAndLeavesTheNormalWindowAlone) {
  Start();
  const size_t requests = instances_.requested_profiles.size();
  const size_t saved = source_.saved.size();
  const size_t first_posts = PostsTo(first_).size();
  Incognito(300);
  // No SetWindowSpace, no Browser asked for a Space, no Space made active.
  EXPECT_FALSE(Bound(300));
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_EQ(source_.saved.size(), saved);
  // The normal window shows what it showed and was told nothing.
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_EQ(PostsTo(first_).size(), first_posts);
}

// Only a tab of an Incognito Space is renamed; a
// standalone incognito window shows the name its Browser reports.
TEST_F(IncognitoWindowTest, ItsTabNamesAreTheFrameworksOwn) {
  Start();
  const ShellId incognito = Incognito(300);
  ASSERT_NE(incognito, 0);
  EXPECT_TRUE(AnyPostHas(incognito, "\"title\":\"New Incognito Tab\""));
  tabs_.windows[301] = OneTab("New Tab", "chrome://newtab/");
  const ShellId second = framework_.IncognitoBrowser(301);
  host_.RunTasks();
  ASSERT_NE(second, 0);
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  EXPECT_TRUE(AnyPostHas(second, "\"title\":\"New Tab\""));
  EXPECT_FALSE(AnyPostHas(second, "New Incognito Tab"));
}

TEST_F(IncognitoWindowTest,
       ItsPageIsToldItIsIncognitoAndGetsNoSpacesPinsOrMarks) {
  Start();
  const ShellId incognito = Incognito(300);
  ASSERT_NE(incognito, 0);
  EXPECT_TRUE(AnyPostHas(incognito, "\"window\":{\"mode\":\"incognito\"}"));
  EXPECT_FALSE(AnyPostHas(incognito, "\"spaces\":"));
  EXPECT_FALSE(AnyPostHas(incognito, "\"pinned\":"));
  EXPECT_FALSE(AnyPostHas(incognito, "\"bookmarks\":"));
  // Its tab list is there.
  EXPECT_TRUE(AnyPostHas(incognito, "New Incognito Tab"));
  // A normal window's page is not told so.
  EXPECT_FALSE(AnyPostHas(first_, "\"window\":"));
}

TEST_F(IncognitoWindowTest, ANewSpaceListIsNotSentToTheIncognitoWindow) {
  Start();
  const ShellId incognito = Incognito(300);
  // Multi-profile: the list of profiles changes; the Space list is sent to
  // every normal window again.
  ProfileInfo first;
  first.id = "Default";
  first.name = "Person 1";
  ProfileInfo work;
  work.id = "Work";
  work.name = "Work";
  controller_.SetProfiles({first, work});
  host_.RunTasks();
  EXPECT_FALSE(AnyPostHas(incognito, "\"spaces\":"));
}

TEST_F(IncognitoWindowTest, CtrlShiftNRunsChromiumsNewIncognitoWindow) {
  Start();
  Key(first_, 100, kVkN, kCtrl | kShift);
  EXPECT_EQ(Calls("exec 100 " + std::to_string(kNewIncognitoWindowIdc)), 1u);
  // From an incognito window too: another one on the same profile.
  const ShellId incognito = Incognito(300);
  Key(incognito, 300, kVkN, kCtrl | kShift);
  EXPECT_EQ(Calls("exec 300 " + std::to_string(kNewIncognitoWindowIdc)), 1u);
}

TEST_F(IncognitoWindowTest, CtrlShiftNDoesNothingWhileTheGateIsShut) {
  Start();
  gate_.open = false;
  Key(first_, 100, kVkN, kCtrl | kShift);
  EXPECT_EQ(Calls("exec 100 " + std::to_string(kNewIncognitoWindowIdc)), 0u);
}

TEST_F(IncognitoWindowTest, TwoIncognitoWindowsAreTwoWindows) {
  Start();
  const ShellId a = Incognito(300);
  const ShellId b = Incognito(400);
  ASSERT_NE(a, 0);
  ASSERT_NE(b, 0);
  EXPECT_NE(a, b);
  EXPECT_EQ(PresentedIn(a), 300);
  EXPECT_EQ(PresentedIn(b), 400);
  // Closing one leaves the other.
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ(host_.close_requests, std::vector<ShellId>{a});
  EXPECT_EQ(PresentedIn(b), 400);
}

TEST_F(IncognitoWindowTest, ItsLastTabClosingClosesTheWindow) {
  Start();
  const ShellId incognito = Incognito(300);
  // An off-the-record Browser never keeps a placeholder: its last tab closes
  // it (browser.cc:1401-1405), and the Phi window goes with it.
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ(host_.close_requests, std::vector<ShellId>{incognito});
  EXPECT_EQ(PresentedIn(first_), 100);
}

TEST_F(IncognitoWindowTest, TheSpaceKeysDoNothingInIt) {
  Start();
  const ShellId incognito = Incognito(300);
  const size_t requests = instances_.requested_profiles.size();
  const size_t posts = PostsTo(incognito).size();
  Key(incognito, 300, kVk2, kCtrl);
  Key(incognito, 300, 0x27, kCtrl | phi_framework::kShellKeyAlt);
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_EQ(PostsTo(incognito).size(), posts);
  EXPECT_EQ(PresentedIn(incognito), 300);
}

TEST_F(IncognitoWindowTest, ThePagesSpaceRequestsDoNothingInIt) {
  Start();
  const ShellId incognito = Incognito(300);
  const size_t requests = instances_.requested_profiles.size();
  const size_t created = source_.created.size();
  Page(incognito, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  Page(incognito,
       "{\"v\":1,\"type\":\"space_create\",\"name\":\"X\",\"icon\":\"\","
       "\"theme\":\"mint\",\"color\":\"#112233\",\"profile\":\"Default\"}");
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
  EXPECT_EQ(source_.created.size(), created);
  EXPECT_FALSE(AnyPostHas(incognito, "\"spaces\":"));
}

TEST_F(IncognitoWindowTest, CtrlDDoesNotBookmarkInIt) {
  Start();
  const ShellId incognito = Incognito(300);
  const size_t calls = source_.bookmarks.calls.size();
  Key(incognito, 300, kVkD, kCtrl);
  EXPECT_EQ(source_.bookmarks.calls.size(), calls);
}

TEST_F(IncognitoWindowTest, ItsTabMenuHasNoPinBookmarkOrSpaceRows) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  Page(incognito, "{\"v\":1,\"type\":\"tab_menu\",\"id\":1,\"x\":30,\"y\":40}");
  const std::string menu = LastMenu(incognito);
  ASSERT_FALSE(menu.empty());
  EXPECT_TRUE(HasItem(menu, "duplicate"));
  EXPECT_TRUE(HasItem(menu, "close"));
  EXPECT_FALSE(HasItem(menu, "pin"));
  EXPECT_FALSE(HasItem(menu, "add_bookmark"));
  EXPECT_FALSE(HasItem(menu, "add_to_folder"));
  EXPECT_FALSE(HasItem(menu, "move_to_space"));
}

TEST_F(IncognitoWindowTest, ItsAreaMenuHasNoSpaceOrFolderRows) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  Page(incognito, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
  const std::string menu = LastMenu(incognito);
  ASSERT_FALSE(menu.empty());
  EXPECT_TRUE(HasItem(menu, "new_tab"));
  EXPECT_TRUE(HasItem(menu, "reopen_closed_tab"));
  for (const char* id :
       {"new_folder", "new_space", "rename_space", "change_icon", "edit_theme",
        "change_profile", "delete_space"}) {
    EXPECT_FALSE(HasItem(menu, id)) << id;
  }
}

TEST_F(IncognitoWindowTest, ItsAppMenuHasNoSpacesSubmenu) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  OpenAppMenu(incognito);
  const std::string menu = LastMenu(incognito);
  ASSERT_FALSE(menu.empty());
  EXPECT_FALSE(HasItem(menu, "app_spaces"));
  EXPECT_FALSE(HasItem(menu, "space:default-space"));
}

TEST_F(IncognitoWindowTest, CtrlNFromItOpensANormalWindowOnTheLastNormalSpace) {
  Start();
  // The normal window shows s2.
  Page(first_, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  tabs_.windows[200] = OneTab("Two", "https://two/");
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  const ShellId incognito = Incognito(300);
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  // Ctrl+N in the incognito window: Chromium opens a Browser of the original
  // profile (browser_commands.cc:1444), not an incognito one.
  tabs_.windows[400] = OneTab("New Tab", "chrome://newtab/");
  const ShellId normal = framework_.ChromiumBrowser(400);
  host_.RunTasks();
  ASSERT_NE(normal, 0);
  ASSERT_FALSE(instances_.bound.empty());
  EXPECT_EQ(instances_.bound.back().first, 400);
  EXPECT_EQ(instances_.bound.back().second, "s2");
}

TEST_F(IncognitoWindowTest, LinksFromOtherWindowsDoNotOpenInIt) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  // The About window's links and the settings pages: the normal window.
  controller_.OpenTabInLastWindow("https://about/");
  EXPECT_EQ(Calls("new_tab 100 'https://about/'"), 1u);
  EXPECT_EQ(Calls("new_tab 300 'https://about/'"), 0u);
}

TEST_F(IncognitoWindowTest, SettingsActOnTheLastNormalWindowsProfile) {
  Start();
  // The normal window shows s3, of profile Work.
  Page(first_, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s3\"}");
  tabs_.windows[200] = OneTab("Work", "https://work/");
  framework_.RequestedBrowser(200, instances_.next_token - 1, "Work");
  host_.RunTasks();
  const ShellId incognito = Incognito(300);
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  EXPECT_EQ(controller_.ProfileForSettings(), "Work");
}

TEST_F(IncognitoWindowTest, ItsSidebarWidthIsNotWrittenToTheAccount) {
  Start();
  const ShellId incognito = Incognito(300);
  const size_t saved = source_.saved_widths.size();
  Page(incognito, "{\"v\":1,\"type\":\"set_sidebar_width\",\"width\":300}");
  host_.RunTasks();
  controller_.OnShellCloseRequested(incognito);
  EXPECT_EQ(source_.saved_widths.size(), saved);
}

TEST_F(IncognitoWindowTest, TheGateShutHoldsAnIncognitoBrowserLikeAnyOther) {
  // Behind the gate no Phi window opens by any path: with no window
  // at all the Browser keeps its own (the fallback path, rule 12).
  gate_.open = false;
  controller_.OnProfileLoaded();
  EXPECT_EQ(Incognito(300), 0);
  EXPECT_EQ(host_.create_calls, 0);
}

TEST_F(IncognitoWindowTest, APageAskingForAttentionRaisesItsIncognitoWindow) {
  Start();
  const ShellId incognito = Incognito(300);
  const size_t requests = instances_.requested_profiles.size();
  const size_t shows = host_.shows.size();
  // window.focus() after the creation: its own window is raised, nothing
  // of Spaces is asked.
  bool handled = false;
  controller_.OnHostedWindowShow(300, /*activate=*/true, &handled);
  EXPECT_TRUE(handled);
  ASSERT_EQ(host_.shows.size(), shows + 1);
  EXPECT_EQ(host_.shows.back(), incognito);
  EXPECT_EQ(instances_.requested_profiles.size(), requests);
}

TEST_F(IncognitoWindowTest, ACancelledCloseKeepsItsBrowserPresented) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnShellCloseRequested(incognito);
  controller_.OnShellCloseCancelled(incognito);
  host_.RunTasks();
  EXPECT_EQ(PresentedIn(incognito), 300);
  EXPECT_FALSE(AnyPostHas(incognito, "\"spaces\":"));
}

TEST_F(IncognitoWindowTest, AStraySignInBrowserIsNeverHeldInIt) {
  Start();
  // The incognito window is the one used last.
  const ShellId incognito = Incognito(300);
  ASSERT_NE(incognito, first_);
  // A sign-in that ended before its Browser came: the Browser is held,
  // hidden, in a normal window, never in the incognito one ("exactly one
  // Browser at a time").
  controller_.ExpectLoginBrowser(77);
  controller_.ForgetLoginBrowser();
  EXPECT_EQ(framework_.RequestedBrowser(500, 77), first_);
}

// The overlay page is a document of its own; it is told its
// window's mode with the shell it belongs to, so that what Phi draws over the
// page is dark as well.
TEST_F(IncognitoWindowTest, ItsOverlayPageIsToldItIsIncognito) {
  Start();
  const ShellId incognito = Incognito(200);
  host_.overlay_log.clear();
  controller_.OnOverlayReady(incognito);
  const std::string head = "post:" + std::to_string(incognito) + ":";
  ASSERT_EQ(host_.overlay_log.size(), 1u);
  ASSERT_EQ(host_.overlay_log[0].rfind(head, 0), 0u) << host_.overlay_log[0];
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"shell\",\"shell\":" +
                         std::to_string(incognito) + ",\"mode\":\"incognito\"}",
                     host_.overlay_log[0].substr(head.size())));
}

TEST_F(IncognitoWindowTest, ANormalWindowsOverlayPageIsToldNoMode) {
  Start();
  Incognito(200);
  host_.overlay_log.clear();
  controller_.OnOverlayReady(first_);
  const std::string head = "post:" + std::to_string(first_) + ":";
  ASSERT_EQ(host_.overlay_log.size(), 1u);
  ASSERT_EQ(host_.overlay_log[0].rfind(head, 0), 0u) << host_.overlay_log[0];
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"shell\",\"shell\":" + std::to_string(first_) + "}",
      host_.overlay_log[0].substr(head.size())));
}

TEST(IncognitoWithoutSpacesTest, ANormalBrowserNeverJoinsAnIncognitoWindow) {
  // No Spaces: the one shell takes every Browser, but never an
  // incognito window.
  FakeShellHost host;
  LinuxShellController plain(&host, &NoResource, 10, 21);
  plain.OnProfileLoaded();
  const ShellId shell = host.shows[0];
  FrameworkDriver framework(&plain, &host);
  const ShellId incognito = framework.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  ASSERT_NE(incognito, shell);
  plain.OnShellClosed(shell);
  EXPECT_NE(framework.ChromiumBrowser(400), incognito);
  host.RunTasks();  // Tasks nobody ran would leak their context.
}

// What an incognito window's menus and keys are, where a
// settings link opens, and that it writes nothing to the stores.

// What Default's history service answers for the off-the-record profile too
// (history_service_factory.cc:92-99 redirects it): pages of the NORMAL
// profile.
std::string NormalVisits() {
  return "[{\"url\":\"https://normal.example/\",\"title\":\"Normal page\","
         "\"visitTime\":1764000000000}]";
}
std::string NormalClosed() {
  return "{\"openTabs\":[],\"recentlyClosed\":[{\"sessionId\":100.0,"
         "\"title\":\"Closed normal\",\"url\":\"https://closed.example/\"}]}";
}

TEST_F(IncognitoWindowTest, ItsHistoryGroupHasOnlyBackAndForward) {
  host_.visited_json[100] = NormalVisits();
  host_.visited_json[300] = NormalVisits();
  tabs_.search_json[100] = NormalClosed();
  tabs_.search_json[300] = NormalClosed();
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  OpenAppMenu(incognito);
  const std::string menu = LastMenu(incognito);
  ASSERT_FALSE(menu.empty());
  // Mac's history menu for an off-the-record profile shows Back and Forward
  // and hides the closed and visited sections and Show Full History
  // (history_menu_bridge.mm:736-764).
  EXPECT_TRUE(HasItem(menu, "app_history"));
  EXPECT_TRUE(HasItem(menu, "app_back"));
  EXPECT_TRUE(HasItem(menu, "app_forward"));
  for (const char* id :
       {"app_history_closed", "app_history_visited", "app_show_history",
        "app_view_archive", "app_closed:100", "app_visited:0"}) {
    EXPECT_FALSE(HasItem(menu, id)) << id;
  }
  EXPECT_EQ(menu.find("Normal page"), std::string::npos);
  EXPECT_EQ(menu.find("Closed normal"), std::string::npos);
}

TEST_F(IncognitoWindowTest, ItNeverAsksForAnotherProfilesVisitedPages) {
  Start();
  Incognito(300);
  for (const int64_t read : host_.visited_reads) {
    EXPECT_NE(read, 300);
  }
}

TEST_F(IncognitoWindowTest, ItsAppMenuHasNoBookmarkRow) {
  Start();
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  OpenAppMenu(incognito);
  const std::string menu = LastMenu(incognito);
  ASSERT_FALSE(menu.empty());
  // Mac hides the Bookmarks menu for an off-the-record window
  // (AppController+Menu.swift:1160, :1261).
  EXPECT_FALSE(HasItem(menu, "app_bookmark_tab"));
  // The rest acts on the incognito Browser as in a normal window.
  for (const char* id :
       {"app_new_tab", "app_new_window", "app_downloads", "app_extensions",
        "app_zoom", "app_print", "app_find", "app_more_tools", "app_settings",
        "app_about", "app_quit"}) {
    EXPECT_TRUE(HasItem(menu, id)) << id;
  }
}

TEST_F(IncognitoWindowTest, ANormalWindowsMenusKeepTheirRows) {
  host_.visited_json[100] = NormalVisits();
  Start();
  Incognito(300);
  OpenAppMenu(first_);
  const std::string menu = LastMenu(first_);
  ASSERT_FALSE(menu.empty());
  for (const char* id :
       {"app_spaces", "app_history_closed", "app_history_visited",
        "app_show_history", "app_bookmark_tab", "app_visited:0"}) {
    EXPECT_TRUE(HasItem(menu, id)) << id;
  }
  Page(first_, "{\"v\":1,\"type\":\"tab_menu\",\"id\":1,\"x\":30,\"y\":40}");
  EXPECT_TRUE(HasItem(LastMenu(first_), "pin"));
  Page(first_, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
  EXPECT_TRUE(HasItem(LastMenu(first_), "new_space"));
}

TEST_F(IncognitoWindowTest, CtrlShiftTAndCtrlNRunChromiumsCommandsOnIt) {
  Start();
  const ShellId incognito = Incognito(300);
  // Chromium's IDC_RESTORE_TAB on the off-the-record Browser: disabled
  // there (no tab restore service off the record), as on Mac.
  Key(incognito, 300, kVkT, kCtrl | kShift);
  EXPECT_EQ(Calls("exec 300 " + std::to_string(kRestoreTabIdc)), 1u);
  // IDC_NEW_WINDOW: Chromium opens a NORMAL window (browser_commands.cc:1444).
  Key(incognito, 300, kVkN, kCtrl);
  EXPECT_EQ(Calls("exec 300 " + std::to_string(kNewWindowIdc)), 1u);
}

// With only incognito windows open, a link of the About or
// settings window opens in a NEW normal Phi window, as Chromium makes a
// normal Browser for a profile that has no tabbed one
// (chrome_pages.cc:312-319: an off-the-record Browser is not the profile's).
TEST_F(IncognitoWindowTest,
       AnAboutLinkWithOnlyIncognitoWindowsOpensANewWindow) {
  const ShellId incognito = OnlyIncognitoOpen();
  const int creates = host_.create_calls;
  const size_t requests = instances_.requested_profiles.size();
  controller_.OpenTabInLastWindow("https://about/");
  host_.RunTasks();
  EXPECT_EQ(Calls("new_tab 300 'https://about/'"), 0u);
  ASSERT_EQ(host_.create_calls, creates + 1);
  ASSERT_EQ(instances_.requested_profiles.size(), requests + 1);
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
  // Its Browser comes; the page opens in it, in the Space it shows.
  tabs_.windows[500] = OneTab("New Tab", "chrome://newtab/");
  const ShellId made =
      framework_.RequestedBrowser(500, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_NE(made, 0);
  EXPECT_NE(made, incognito);
  EXPECT_EQ(Calls("new_tab 500 'https://about/'"), 1u);
  ASSERT_FALSE(instances_.bound.empty());
  EXPECT_EQ(instances_.bound.back().first, 500);
  EXPECT_EQ(instances_.bound.back().second, "default-space");
}

TEST_F(IncognitoWindowTest,
       ASettingsDataLinkWithOnlyIncognitoWindowsUsesItsProfile) {
  OnlyIncognitoOpen();
  controller_.OpenProfilePage("Work", "chrome://settings/");
  host_.RunTasks();
  ASSERT_FALSE(instances_.requested_profiles.empty());
  EXPECT_EQ(instances_.requested_profiles.back(), "Work");
  tabs_.windows[500] = OneTab("New Tab", "chrome://newtab/");
  framework_.RequestedBrowser(500, instances_.next_token - 1, "Work");
  host_.RunTasks();
  EXPECT_EQ(Calls("new_tab 500 'chrome://settings/'"), 1u);
  ASSERT_FALSE(instances_.bound.empty());
  EXPECT_EQ(instances_.bound.back().second, "s3");
}

TEST_F(IncognitoWindowTest, NoLinkOpensANewWindowWhileTheGateIsShut) {
  OnlyIncognitoOpen();
  gate_.open = false;
  const int creates = host_.create_calls;
  controller_.OpenTabInLastWindow("https://about/");
  EXPECT_EQ(host_.create_calls, creates);
}

// Its page draws no pinned grid: a move from it asks no store and sends no
// pinned slice.
TEST_F(IncognitoWindowTest, ADraggedPinnedCellIsNotItsRequest) {
  Start();
  const ShellId incognito = Incognito(300);
  source_.pins.calls.clear();
  host_.posts.clear();
  Page(incognito, R"({"v":1,"type":"pin_move","guid":"A","before_guid":""})");
  EXPECT_TRUE(source_.pins.calls.empty());
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(IncognitoWindowTest, ItWritesNothingToTheStores) {
  Start();
  const size_t pins = source_.pins.calls.size();
  const size_t marks = source_.bookmarks.calls.size();
  const size_t saved = source_.saved.size();
  const size_t widths = source_.saved_widths.size();
  const ShellId incognito = Incognito(300);
  // What a normal window writes: the last Space (a Space key), the sidebar
  // width (a drag, then the close), the pinned and bookmark records (its
  // tab list is sent). The incognito window does all of that and writes none.
  controller_.OnShellActivated(incognito);
  host_.RunTasks();
  Key(incognito, 300, kVk2, kCtrl);
  Page(incognito, "{\"v\":1,\"type\":\"set_sidebar_width\",\"width\":320}");
  // Its tab list is read and sent again (a cancelled close re-presents it).
  tabs_.windows[300] = OneTab("Other", "https://other/");
  controller_.OnShellCloseRequested(incognito);
  controller_.OnShellCloseCancelled(incognito);
  host_.RunTasks();
  controller_.OnShellCloseRequested(incognito);
  controller_.OnShellClosed(incognito);
  EXPECT_EQ(source_.pins.calls.size(), pins);
  EXPECT_EQ(source_.bookmarks.calls.size(), marks);
  EXPECT_EQ(source_.saved.size(), saved);
  EXPECT_EQ(source_.saved_widths.size(), widths);
}

TEST_F(IncognitoWindowTest, ALinkWhoseBrowserIsRefusedLeavesNoEmptyWindow) {
  const ShellId incognito = OnlyIncognitoOpen();
  instances_.next_token_fails = true;
  const int creates = host_.create_calls;
  controller_.OpenTabInLastWindow("https://about/");
  // A shell was made for it and closed again: the incognito window is the
  // only Phi window still.
  ASSERT_EQ(host_.create_calls, creates + 1);
  ASSERT_FALSE(host_.closes.empty());
  EXPECT_NE(host_.closes.back(), incognito);
  EXPECT_TRUE(controller_.OwnsInstance(300));
}

TEST_F(IncognitoWindowTest, NoDataLinkOpensANewWindowWhileTheGateIsShut) {
  OnlyIncognitoOpen();
  gate_.open = false;
  const int creates = host_.create_calls;
  controller_.OpenProfilePage("Default", "chrome://settings/");
  EXPECT_EQ(host_.create_calls, creates);
}

TEST_F(IncognitoWindowTest, SignOutClosesTheIncognitoWindowsWithTheNormalOnes) {
  Start();
  const ShellId a = Incognito(300);
  const ShellId b = Incognito(400);
  // Every Phi window, both kinds (Mac
  // SpaceSessionControllersManager.swift:1233-1250 closes every window
  // controller).
  controller_.CloseAllWindows();
  EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), first_),
            host_.closes.end());
  EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), a),
            host_.closes.end());
  EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), b),
            host_.closes.end());
  EXPECT_FALSE(controller_.OwnsInstance(300));
  EXPECT_FALSE(controller_.OwnsInstance(400));
}

// The "..." menu's New Incognito Window row (Windows
// phi_app_menu.cc:227-228, after New Window; Mac's File menu row with
// Cmd+Shift+N, Shortcuts.swift:625) runs what Ctrl+Shift+N runs, in both
// kinds of window.
TEST_F(IncognitoWindowTest, TheMenuRowOpensAnIncognitoWindowFromEitherKind) {
  Start();
  OpenAppMenu(first_);
  ASSERT_TRUE(HasItem(LastMenu(first_), "app_new_incognito_window"));
  ChooseIn(first_, "app_new_incognito_window");
  EXPECT_EQ(Calls("exec 100 " + std::to_string(kNewIncognitoWindowIdc)), 1u);
  const ShellId incognito = Incognito(300);
  controller_.OnOverlayReady(incognito);
  OpenAppMenu(incognito);
  ASSERT_TRUE(HasItem(LastMenu(incognito), "app_new_incognito_window"));
  ChooseIn(incognito, "app_new_incognito_window");
  EXPECT_EQ(Calls("exec 300 " + std::to_string(kNewIncognitoWindowIdc)), 1u);
}

TEST_F(IncognitoWindowTest, TheMenuRowDoesNothingWhileTheGateIsShut) {
  Start();
  OpenAppMenu(first_);
  gate_.open = false;
  ChooseIn(first_, "app_new_incognito_window");
  EXPECT_EQ(Calls("exec 100 " + std::to_string(kNewIncognitoWindowIdc)), 0u);
}

}  // namespace
}  // namespace phi_client
