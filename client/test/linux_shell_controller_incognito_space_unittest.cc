// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An Incognito Space is made in a Phi window, shown in
// every window's strip and switched to and from. It is a runtime record that
// the store never sees (Mac SpaceManager.swift:181-185, :3190, :8530); its
// Browsers are asked for off the record, in the session all Incognito Spaces
// share (phi_framework_api.h CreateRequest::incognito). Driven through the
// controller's public interface with the fake framework.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {
namespace {

// The chord makes an Incognito Space in the window it was
// pressed in and switches that window to it (Mac AppController+Menu.swift:
// 2903-2911); its Browser is asked for off the record and presented when it
// comes. Alone it is "Incognito", after the stored Spaces.
TEST_F(IncognitoSpaceTest, TheChordMakesOneSwitchesToItAndPresentsItsBrowser) {
  Start();
  NewIncognitoSpace(first_, 100);
  EXPECT_EQ(instances_.incognito_requests, 1);
  EXPECT_TRUE(instances_.requested_profiles.empty())
      << "never a Browser of a profile named PhiIncognitoSpace";
  EXPECT_EQ(CurrentOf(first_), kFirst);
  const std::string spaces = LastSpaces(first_);
  const std::vector<std::string> ids = SpaceIds(first_);
  const auto s3 = std::find(ids.begin(), ids.end(), "s3");
  EXPECT_NE(s3, ids.end());
  EXPECT_GT(std::find(ids.begin(), ids.end(), kFirst), s3);
  EXPECT_NE(spaces.find("\"name\":\"Incognito\""), std::string::npos);
  EXPECT_NE(spaces.find("\"icon\":\"emoji:1F977\""), std::string::npos);
  EXPECT_NE(spaces.find("\"kind\":\"incognito\""), std::string::npos);
  EXPECT_GE(host_.unpresents, 1) << "the Space left is hidden at once";
  Arrives(200);
  EXPECT_EQ(PresentedIn(first_), 200);
  ASSERT_FALSE(instances_.bound.empty());
  EXPECT_EQ(instances_.bound.back(),
            (std::pair<int64_t, std::string>{200, kFirst}));
}

TEST_F(IncognitoSpaceTest, TheMenuRowDoesWhatTheChordDoes) {
  Start();
  OpenAppMenu(first_);
  const std::string menu = LastMenu(first_);
  ASSERT_TRUE(HasItem(menu, "app_new_incognito_space"));
  // Right under New Incognito Window (Windows phi_app_menu.cc:227-231).
  EXPECT_GT(menu.find("\"app_new_incognito_space\""),
            menu.find("\"app_new_incognito_window\""));
  EXPECT_LT(menu.find("\"app_new_incognito_space\""),
            menu.find("\"app_reopen_tab\""));
  ChooseIn(first_, "app_new_incognito_space");
  EXPECT_EQ(instances_.incognito_requests, 1);
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

// Every use makes another one: "Incognito 1", "Incognito 2".
TEST_F(IncognitoSpaceTest, EachUseMakesAnotherOne) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  EXPECT_EQ(instances_.incognito_requests, 2);
  EXPECT_EQ(CurrentOf(first_), kSecond);
  const std::string spaces = LastSpaces(first_);
  EXPECT_NE(spaces.find("\"name\":\"Incognito 1\""), std::string::npos);
  EXPECT_NE(spaces.find("\"name\":\"Incognito 2\""), std::string::npos);
}

// Mac undoes the whole action when the Space's Browser cannot be had
// (AppController+Menu.swift:2918-2936): no Space is left in the strip and
// the window stays where it was.
TEST_F(IncognitoSpaceTest, ARefusedRequestLeavesNoSpaceAndTheWindowWhereItWas) {
  Start();
  instances_.next_incognito_fails = true;
  NewIncognitoSpace(first_, 100);
  EXPECT_EQ(instances_.incognito_requests, 1);
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_EQ(LastSpaces(first_).find("space.incognito"), std::string::npos);
  EXPECT_EQ(PresentedIn(first_), 100);
  EXPECT_EQ(host_.unpresents, 0);
  // The next one starts again at the lowest number.
  instances_.next_incognito_fails = false;
  NewIncognitoSpace(first_, 100);
  EXPECT_NE(LastSpaces(first_).find("\"name\":\"Incognito\""),
            std::string::npos);
}

// The window is looked up again after the call out; a window that
// closed inside the request leaves no Space behind.
TEST_F(IncognitoSpaceTest, AWindowThatClosesInsideTheRequestLeavesNoSpace) {
  Start();
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  instances_.on_incognito_request = [&](uint64_t) {
    controller_.OnShellClosed(first_);
  };
  NewIncognitoSpace(first_, 100);
  instances_.on_incognito_request = nullptr;
  EXPECT_EQ(LastSpaces(second).find("space.incognito"), std::string::npos);
}

// The window that did not ask gets the item in its strip and stays where it
// is (as for a new Space).
TEST_F(IncognitoSpaceTest, AnotherWindowListsItAndDoesNotSwitch) {
  Start();
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  host_.RunTasks();
  NewIncognitoSpace(first_, 100);
  EXPECT_NE(LastSpaces(second).find(kFirst), std::string::npos);
  EXPECT_EQ(CurrentOf(second), "default-space");
}

// Mac SpaceManager.swift:8530: an Incognito Space is never recorded as the
// last active one, so the next start lands on a stored Space.
TEST_F(IncognitoSpaceTest, SwitchingToItIsNotSaved) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2.
  Arrives(150);
  source_.saved.clear();
  NewIncognitoSpace(first_, 150);
  Arrives(200);
  EXPECT_TRUE(source_.saved.empty());
  Key(first_, 200, kVk1 + 2, kCtrl);  // s3.
  EXPECT_EQ(source_.saved, (std::vector<std::string>{"s3"}));
}

// Mac SpaceManager.swift:5163-5171: the window's Space before is the last
// normal one. Seen where it is used: the current Space deleted, the window
// goes to it.
TEST_F(IncognitoSpaceTest, TheSpaceBeforeIsTheLastNormalOneThroughTwo) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2.
  Arrives(150);
  NewIncognitoSpace(first_, 150);
  Arrives(200);
  NewIncognitoSpace(first_, 200);
  Arrives(250);
  Key(first_, 250, kVk1 + 2, kCtrl);  // s3.
  Arrives(300);
  OpenAreaMenu(first_);
  ChooseIn(first_, "delete_space");
  // The confirmation is a dialog of the overlay: its Delete button.
  const std::string open = port_.posts.back().json;
  const std::string id = std::to_string(OverlayId(open));
  controller_.OnOverlayMessage(
      first_,
      ("{\"v\":1,\"type\":\"button\",\"id\":" + id + ",\"button\":\"delete\"}")
          .c_str());
  host_.RunTasks();
  EXPECT_EQ(CurrentOf(first_), "s2");
}

// Ctrl+1..9 and the next / previous chords count it.
TEST_F(IncognitoSpaceTest, ThePositionAndNeighbourChordsReachIt) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);  // default-space.
  EXPECT_EQ(CurrentOf(first_), "default-space");
  Key(first_, 100, kVk1 + 3, kCtrl);  // The fourth: the Incognito Space.
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_EQ(PresentedIn(first_), 200) << "its Browser is kept: shown again";
  Key(first_, 200, kVkRight, kCtrl | kAlt);  // Wraps to the first.
  EXPECT_EQ(CurrentOf(first_), "default-space");
  Key(first_, 100, kVkLeft, kCtrl | kAlt);  // Back to the last.
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

TEST_F(IncognitoSpaceTest, NothingHappensWhileTheGateIsShut) {
  Start();
  gate_.open = false;
  NewIncognitoSpace(first_, 100);
  OpenAppMenu(first_);
  ChooseIn(first_, "app_new_incognito_space");
  EXPECT_EQ(instances_.incognito_requests, 0);
  EXPECT_EQ(CurrentOf(first_), "default-space");
}

// Mac SpaceManager.swift:8925-8927: signing out ends them all.
TEST_F(IncognitoSpaceTest, SigningOutDropsEveryIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  controller_.CloseAllWindows();
  controller_.OpenPhiWindow();
  const ShellId again = host_.shows.back();
  controller_.OnShellPageReady(again);
  host_.RunTasks();
  EXPECT_NE(LastSpaces(again).find("default-space"), std::string::npos);
  EXPECT_EQ(LastSpaces(again).find("space.incognito"), std::string::npos);
}

TEST_F(IncognitoSpaceTest, AnotherAccountsStoreDropsEveryIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  controller_.CloseAllWindows();
  GuardedSource other;
  other.spaces = {StyledSpace("default-space")};
  controller_.SetSpaces(&other, &instances_);
  controller_.OpenPhiWindow();
  const ShellId again = host_.shows.back();
  controller_.OnShellPageReady(again);
  host_.RunTasks();
  EXPECT_EQ(LastSpaces(again).find("space.incognito"), std::string::npos);
}

// The same account's store opened again by Try Again
// is no account switch: the Incognito Spaces stay (they are runtime
// records the store never holds, Mac SpaceManager.swift:181-185; Mac ends
// them only when the account is unbound, :8925-8927), the window stays,
// and the new store's Spaces join them.
TEST_F(IncognitoSpaceTest, TheSameStoreOpenedAgainKeepsEveryIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  const size_t shows = host_.shows.size();
  GuardedSource again;
  again.spaces = {StyledSpace("default-space"), StyledSpace("s9")};
  controller_.ReplaceStore(&again);
  host_.RunTasks();
  const std::vector<std::string> ids = SpaceIds(first_);
  EXPECT_NE(std::find(ids.begin(), ids.end(), "s9"), ids.end());
  EXPECT_NE(std::find(ids.begin(), ids.end(), kFirst), ids.end());
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_EQ(shows, host_.shows.size());
  controller_.ReplaceStore(&source_);  // `again` goes before the controller.
}

// Mac AppController+Menu.swift:3862-3877 (Edit Theme: a Linux choice):
// the rows that would change the stored Space are disabled for it, in the
// tab area's menu ... Change Icon stays on (Mac
// keeps it, the icon lives on the runtime record).
TEST_F(IncognitoSpaceTest, ItsRowsInTheAreaMenuAreDisabled) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  OpenAreaMenu(first_);
  const std::string menu = LastMenu(first_);
  EXPECT_EQ(RowEnabled(menu, "new_space"), std::optional<bool>(true));
  EXPECT_EQ(RowEnabled(menu, "rename_space"), std::optional<bool>(false));
  EXPECT_EQ(RowEnabled(menu, "change_icon"), std::optional<bool>(true));
  EXPECT_EQ(RowEnabled(menu, "edit_theme"), std::optional<bool>(false));
  EXPECT_EQ(RowEnabled(menu, "delete_space"), std::optional<bool>(false));
  // Change Profile's rows too.
  EXPECT_EQ(RowEnabled(menu, "change_profile:Default"),
            std::optional<bool>(false));
  // A normal Space's rows stay as they were.
  Key(first_, 200, kVk1, kCtrl);
  OpenAreaMenu(first_);
  const std::string normal = LastMenu(first_);
  EXPECT_EQ(RowEnabled(normal, "rename_space"), std::optional<bool>(true));
  EXPECT_EQ(RowEnabled(normal, "edit_theme"), std::optional<bool>(true));
  EXPECT_EQ(RowEnabled(normal, "delete_space"), std::optional<bool>(true));
}

// ... and in the "..." menu's Spaces submenu.
TEST_F(IncognitoSpaceTest, ItsRowsInTheAppMenuAreDisabled) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  OpenAppMenu(first_);
  const std::string menu = LastMenu(first_);
  ASSERT_TRUE(HasItem(menu, "app_spaces"));
  EXPECT_EQ(RowEnabled(menu, "rename_space"), std::optional<bool>(false));
  EXPECT_EQ(RowEnabled(menu, "change_icon"), std::optional<bool>(true));
  EXPECT_EQ(RowEnabled(menu, "edit_theme"), std::optional<bool>(false));
  EXPECT_EQ(RowEnabled(menu, "delete_space"), std::optional<bool>(false));
  // No history of the normal profile while it is shown.
  EXPECT_FALSE(HasItem(menu, "app_history_visited"));
  EXPECT_FALSE(HasItem(menu, "app_history_closed"));
}

// Delete needs a second stored Space (Mac canDeleteSpace counts userSpaces,
// SpaceManager.swift:1249-1254): an Incognito Space is not one.
TEST_F(IncognitoSpaceTest, ItDoesNotCountAsASecondSpaceForDelete) {
  source_.spaces = {StyledSpace("default-space")};
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);
  OpenAreaMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "delete_space"),
            std::optional<bool>(false));
  OpenAppMenu(first_);
  EXPECT_EQ(RowEnabled(LastMenu(first_), "delete_space"),
            std::optional<bool>(false));
}

// Nothing of a page or menu action reaches the store for it (GuardedSource
// fails the test otherwise).
TEST_F(IncognitoSpaceTest, ItsActionsNeverReachTheStore) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  // The icon picker's whole path: the menu's Change Icon, the page's
  // answer, a chosen icon (it lands on the runtime record).
  OpenAreaMenu(first_);
  ChooseIn(first_, "change_icon");
  Page(first_, std::string("{\"v\":1,\"type\":\"icon_picker\",\"space_id\":"
                           "\"") +
                   kFirst +
                   "\",\"x\":10,\"y\":40,\"width\":24,\"height\":24,"
                   "\"view_width\":1000,\"view_height\":700}");
  for (size_t i = port_.posts.size(); i-- > 0;) {
    const std::string& json = port_.posts[i].json;
    if (json.find("\"kind\":\"icon_picker\"") != std::string::npos &&
        json.find("\"type\":\"open\"") != std::string::npos) {
      controller_.OnOverlayMessage(
          first_,
          ("{\"v\":1,\"type\":\"choose\",\"id\":" +
           std::to_string(OverlayId(json)) + ",\"item\":\"phi:phi-icon-mail\"}")
              .c_str());
      host_.RunTasks();
      break;
    }
  }
  // The theme strip's whole path, the same way.
  OpenAreaMenu(first_);
  ChooseIn(first_, "edit_theme");
  Page(first_, std::string("{\"v\":1,\"type\":\"theme_picker\",\"space_id\":"
                           "\"") +
                   kFirst +
                   "\",\"x\":10,\"y\":40,\"width\":24,\"height\":24,"
                   "\"view_width\":1000,\"view_height\":700}");
  for (size_t i = port_.posts.size(); i-- > 0;) {
    const std::string& json = port_.posts[i].json;
    if (json.find("\"kind\":\"theme_picker\"") != std::string::npos &&
        json.find("\"type\":\"open\"") != std::string::npos) {
      controller_.OnOverlayMessage(
          first_, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                   std::to_string(OverlayId(json)) + ",\"item\":\"mint\"}")
                      .c_str());
      host_.RunTasks();
      break;
    }
  }
  EXPECT_TRUE(source_.updates.empty());
  EXPECT_TRUE(source_.themes.empty());
}

// The New Space form works in it and makes a stored Space, appended (the
// Incognito Space is no place in the store's list).
TEST_F(IncognitoSpaceTest, TheFormMakesAStoredSpaceFromIt) {
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  Page(first_,
       "{\"v\":1,\"type\":\"space_create\",\"name\":\"P\",\"icon\":\"phi:"
       "phi-icon-mail\",\"theme\":\"mint\",\"color\":\"#8AE25A\","
       "\"profile\":\"Default\"}");
  ASSERT_EQ(source_.created.size(), 1u);
  EXPECT_EQ(source_.created[0].second, "");
  EXPECT_EQ(source_.created[0].first.name, "P");
  EXPECT_EQ(CurrentOf(first_), "new-1");
  ASSERT_FALSE(instances_.requested_profiles.empty());
  EXPECT_EQ(instances_.requested_profiles.back(), "Default");
}

// First 4: from a window that takes no part in Spaces it acts on the normal
// Phi window used last (Mac currentSpacesSlot falls back to keySlot,
// AppController+Menu.swift:2694-2697).
TEST_F(IncognitoSpaceTest, FromAnIncognitoWindowItActsOnTheLastNormalWindow) {
  Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId incognito = framework_.IncognitoBrowser(300);
  host_.RunTasks();
  ASSERT_NE(incognito, 0);
  NewIncognitoSpace(incognito, 300);
  EXPECT_EQ(instances_.incognito_requests, 1);
  EXPECT_EQ(CurrentOf(first_), kFirst);
}

// First 1: the settings window's profile is a listed one; an Incognito
// Space's is not.
TEST_F(IncognitoSpaceTest, TheSettingsProfileIsNeverTheIncognitoOne) {
  Start();
  NewIncognitoSpace(first_, 100);
  EXPECT_EQ(controller_.ProfileForSettings(), "Default");
}

// The Profiles pane counts stored Spaces only (protocol README: an Incognito
// Space counts for no profile).
TEST_F(IncognitoSpaceTest, TheClientsStoredListHasNoIncognitoSpace) {
  Start();
  NewIncognitoSpace(first_, 100);
  for (const SpaceInfo& space : controller_.spaces()) {
    EXPECT_FALSE(IsIncognitoSpaceId(space.id));
  }
  EXPECT_EQ(controller_.spaces().size(), 3u);
}

// With it shown, the window keeps no profile data: no pinned or
// bookmark slices are made for it, and none is written.
TEST_F(IncognitoSpaceTest, ItsWindowAsksForNoVisitedPages) {
  Start();
  host_.visited_reads.clear();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  EXPECT_EQ(
      std::count(host_.visited_reads.begin(), host_.visited_reads.end(), 200),
      0);
}

// First 2: the window's answers follow the Space of the Browser it presents
// (Mac isIncognito is the presented session's own, BrowserState.swift:
// 631-636), so the History rows are there exactly while a normal
// Space's Browser is presented: through normal -> Incognito Space -> normal,
// the moment the current Space has flipped and the old Browser is still
// presented included.
TEST_F(IncognitoSpaceTest, TheAnswersFollowThePresentedSpaceThroughASwitch) {
  const std::string visits =
      "[{\"url\":\"https://seen/\",\"title\":\"Seen page\","
      "\"visitTime\":1764000000000}]";
  host_.visited_json[100] = visits;
  host_.visited_json[200] = visits;
  Start();
  NewIncognitoSpace(first_, 100);
  Arrives(200);
  OpenAppMenu(first_);
  EXPECT_FALSE(HasItem(LastMenu(first_), "app_history_visited"));
  // Back to the normal Space: in the middle, the Incognito Space's Browser
  // is still the presented one.
  std::optional<bool> history_in_between;
  host_.on_post = [&](ShellId shell) {
    if (shell == first_ && !history_in_between &&
        CurrentOf(first_) == "default-space") {
      host_.on_post = nullptr;
      OpenAppMenu(first_);
      history_in_between = HasItem(LastMenu(first_), "app_history_visited");
    }
  };
  Key(first_, 200, kVk1, kCtrl);
  host_.on_post = nullptr;
  EXPECT_EQ(history_in_between, std::optional<bool>(false));
  OpenAppMenu(first_);
  EXPECT_TRUE(HasItem(LastMenu(first_), "app_history_visited"));
  // And into it again: the normal Browser is presented until its own is.
  history_in_between.reset();
  host_.on_post = [&](ShellId shell) {
    if (shell == first_ && !history_in_between && CurrentOf(first_) == kFirst) {
      host_.on_post = nullptr;
      OpenAppMenu(first_);
      history_in_between = HasItem(LastMenu(first_), "app_history_visited");
    }
  };
  Key(first_, 100, kVk1 + 3, kCtrl);
  host_.on_post = nullptr;
  EXPECT_EQ(history_in_between, std::optional<bool>(true));
  OpenAppMenu(first_);
  EXPECT_FALSE(HasItem(LastMenu(first_), "app_history_visited"));
}

// The window moves on inside a call out after the Browser was asked for (the
// page picks another Space as the switch is posted): the Incognito Space was
// made and stays, and its Browser, when it comes, is kept for it.
TEST_F(IncognitoSpaceTest, AWindowThatMovesOnAfterTheRequestKeepsTheSpace) {
  Start();
  bool moved = false;
  host_.on_post = [&](ShellId shell) {
    if (!moved && shell == first_ && CurrentOf(first_) == kFirst) {
      moved = true;
      controller_.OnShellPageMessage(
          first_,
          "{\"v\":1,\"type\":\"space_select\",\"space_id\":"
          "\"default-space\"}");
    }
  };
  NewIncognitoSpace(first_, 100);
  host_.on_post = nullptr;
  ASSERT_TRUE(moved);
  EXPECT_EQ(CurrentOf(first_), "default-space");
  EXPECT_NE(LastSpaces(first_).find(kFirst), std::string::npos);
  Arrives(200);
  Key(first_, 100, kVk1 + 3, kCtrl);
  EXPECT_EQ(CurrentOf(first_), kFirst);
  EXPECT_EQ(PresentedIn(first_), 200);
}

// Its row in the strip's "more Spaces" list carries no profile name
// (the normal Spaces' rows do).
TEST_F(IncognitoSpaceTest, ItsRowInTheMoreSpacesListHasNoProfileName) {
  Start();
  NewIncognitoSpace(first_, 100);
  Page(first_, "{\"v\":1,\"type\":\"space_overflow\",\"x\":200,\"y\":60}");
  const std::string menu = LastMenu(first_);
  const std::string own = OverlayMenuRow(menu, std::string("space:") + kFirst);
  ASSERT_FALSE(own.empty()) << menu;
  EXPECT_EQ(own.find("\"detail\""), std::string::npos) << own;
  EXPECT_NE(OverlayMenuRow(menu, "space:s2").find("\"detail\":\"Your Phi\""),
            std::string::npos);
}

// The row of a new tab page in an Incognito
// Space is "New Incognito Tab" as on Mac (Tab.swift:721-723), though the
// framework reports Chromium's "New Tab" for it (new_tab_ui.cc:90-100: the
// off-the-record profile of an Incognito Space is not IsIncognitoProfile()).
// The last state message to `shell` with a tabs slice, as compact JSON with
// sorted keys; "" for none.
std::string LastTabs(FakeShellHost& host, ShellId shell) {
  for (size_t i = host.posts.size(); i-- > 0;) {
    const std::string& json = host.posts[i].json;
    if (host.posts[i].shell == shell && HasStateSlice(json, "tabs")) {
      return Canonical(json);
    }
  }
  return "";
}

// The nav slice's title of that message, "<none>" for none.
std::string LastNavTitle(FakeShellHost& host, ShellId shell) {
  const std::optional<base::Value> nav =
      StateSlice(LastTabs(host, shell), "nav");
  const std::string* title =
      nav && nav->is_dict() ? nav->GetDict().FindString("title") : nullptr;
  return title ? *title : "<none>";
}

TabsSnapshot NewTabPage(const char* title) {
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 1;
  tab.title = title;
  tab.url = "chrome://newtab/";
  tab.active = true;
  snapshot.items.push_back(tab);
  snapshot.nav.url = tab.url;
  snapshot.nav.title = title;
  return snapshot;
}

TEST_F(IncognitoSpaceTest, ItsNewTabPageRowIsNamedNewIncognitoTab) {
  Start();
  NewIncognitoSpace(first_, 100);
  tabs_.windows[200] = NewTabPage("New Tab");
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  const std::string rows = LastTabs(host_, first_);
  EXPECT_NE(rows.find("\"title\":\"New Incognito Tab\""), std::string::npos)
      << rows;
  EXPECT_EQ(rows.find("\"title\":\"New Tab\""), std::string::npos) << rows;
  // The window's own title for the active tab follows.
  EXPECT_EQ("New Incognito Tab", LastNavTitle(host_, first_)) << rows;
}

// A later change of the Browser (the framework's title update) is named the
// same way, not only the first snapshot.
TEST_F(IncognitoSpaceTest, ALaterUpdateOfTheNewTabPageIsNamedTheSame) {
  Start();
  NewIncognitoSpace(first_, 100);
  tabs_.windows[200] = NewTabPage("New Tab");
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ViewOf view(200, NewTabPage("New Tab"));
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kNavigation);
  host_.RunTasks();
  const std::string rows = LastTabs(host_, first_);
  EXPECT_NE(rows.find("New Incognito Tab"), std::string::npos) << rows;
  EXPECT_EQ(rows.find("\"title\":\"New Tab\""), std::string::npos) << rows;
}

TEST_F(IncognitoSpaceTest, AnIncognitoTabOnAnotherPageKeepsItsPageTitle) {
  Start();
  NewIncognitoSpace(first_, 100);
  TabsSnapshot page = NewTabPage("Some Page");
  page.items[0].url = "http://127.0.0.1/page";
  tabs_.windows[200] = page;
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  const std::string rows = LastTabs(host_, first_);
  EXPECT_NE(rows.find("\"title\":\"Some Page\""), std::string::npos) << rows;
  EXPECT_EQ(rows.find("New Incognito Tab"), std::string::npos) << rows;
}

TEST_F(IncognitoSpaceTest, ANormalSpacesNewTabPageStaysNewTab) {
  tabs_.windows[100] = NewTabPage("New Tab");
  controller_.OnProfileLoaded();
  first_ = host_.shows.empty() ? 0 : host_.shows[0];
  controller_.OnOverlayReady(first_);
  framework_.ChromiumBrowser(100);
  host_.RunTasks();
  controller_.OnShellPageReady(first_);
  host_.RunTasks();
  const std::string rows = LastTabs(host_, first_);
  EXPECT_NE(rows.find("\"title\":\"New Tab\""), std::string::npos) << rows;
  EXPECT_EQ(rows.find("New Incognito Tab"), std::string::npos) << rows;
}

// Back in a normal Space the same shell shows the normal names again.
TEST_F(IncognitoSpaceTest, LeavingTheIncognitoSpaceGivesTheNormalNameBack) {
  Start();
  NewIncognitoSpace(first_, 100);
  tabs_.windows[200] = NewTabPage("New Tab");
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  host_.RunTasks();
  ASSERT_NE(LastTabs(host_, first_).find("New Incognito Tab"),
            std::string::npos);
  tabs_.windows[100] = NewTabPage("New Tab");
  Key(first_, 200, kVk1, kCtrl);  // default-space.
  Arrives(150);
  const std::string rows = LastTabs(host_, first_);
  EXPECT_EQ(rows.find("New Incognito Tab"), std::string::npos) << rows;
}

}  // namespace
}  // namespace phi_client::incognito_space_test
