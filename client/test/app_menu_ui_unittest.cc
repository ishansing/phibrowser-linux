// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The "..." menu module alone, driven through its interface
// with the shared fake of the narrow host it is given: that it stands
// without the shell controller. What each row does for the user is proved
// through the controller (linux_shell_controller_menus_unittest.cc); these
// show the module's own contract: what the menu lists for a window, that a
// chosen row comes back as the right command and nothing runs in the module,
// that a row acts on what the menu listed when it opened, re-entry while the
// menu is gathered, a window gone or presenting another Browser
// before the choice, and the "..." button's box. The expected behaviour is
// the code's before the module (f479cda:client/linux_shell_menus.cc:188-345).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/app_menu.h"
#include "client/app_menu_ui.h"
#include "client/command_host.h"
#include "client/extension_list.h"
#include "client/key_commands.h"
#include "client/menu_command.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/profile_list.h"
#include "client/recent_history.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using Kind = MenuCommand::Kind;

constexpr ShellId kShell = 7;
constexpr int64_t kBrowser = 100;

SpaceInfo Space(const char* id, const char* name) {
  SpaceInfo space;
  space.id = id;
  space.name = name;
  space.profile_id = "Default";
  return space;
}

class AppMenuUiTest : public testing::Test {
 protected:
  AppMenuUiTest() : host_(&port_), menu_(host_) {
    host_.presented[kShell] = kBrowser;
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
    host_.space_list = {Space("s1", "Home"), Space("s2", "Work")};
    host_.current_spaces[kShell] = {"s1", "Default"};
    ProfileInfo other;
    other.id = "p2";
    other.name = "Other";
    host_.profiles = {other};
    host_.tabs.search_json[kBrowser] =
        R"j({"openTabs":[],"recentlyClosed":[)j"
        R"j({"sessionId":7.0,"title":"Seven","url":"https://seven/"}]})j";
    host_.visited_json[kBrowser] = R"j([{"url":"https://v0/","title":"V0"}])j";
  }

  // A click on the "..." button whose box is 24 square at (250, 32).
  void Click() {
    PageAction action;
    action.kind = PageActionKind::kAppMenu;
    action.x = 250;
    action.y = 32;
    action.width = 24;
    action.height = 24;
    menu_.OnButtonClick(kShell, action);
  }
  // The last menu the overlay was told to open: its JSON, "" for none.
  std::string LastMenu() const {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (json.find("\"type\":\"open\"") != std::string::npos &&
          json.find("\"kind\":\"menu\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  bool Lists(const std::string& id) const {
    return LastMenu().find("\"id\":\"" + id + "\"") != std::string::npos;
  }
  // Chooses `item` in the open menu (modal items are numbered from 1: `id`
  // is the menu's turn).
  void Choose(const std::string& item, int id = 1) {
    host_.Overlay().OnOverlayMessage(
        kShell, R"({"v":1,"type":"choose","id":)" + std::to_string(id) +
                    R"(,"item":")" + item + R"("})");
  }
  // The one command the last choice ran.
  MenuCommand Ran() {
    EXPECT_EQ(host_.menu_commands.size(), 1U);
    return host_.menu_commands.empty() ? MenuCommand()
                                       : host_.menu_commands.back().second;
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  AppMenuUi menu_;
};

TEST_F(AppMenuUiTest, TheMenuOpensUnderTheButtonWhoseBoxItKeeps) {
  Click();
  EXPECT_NE(LastMenu().find("\"x\":250,\"y\":58"), std::string::npos)
      << LastMenu();
  const OverlayRect box = menu_.Button(kShell);
  EXPECT_EQ(box.x, 250);
  EXPECT_EQ(box.y, 32);
  EXPECT_EQ(box.width, 24);
  EXPECT_EQ(box.height, 24);
}

// The button at the Balanced web header's right end opens the
// menu with its right edge on the button's (Windows
// phi_shell_window.cc:2980-2991): the origin is the button's right edge, 2
// below it, and the overlay's page, which knows the menu's width, ends the
// menu there (ui/src/overlay/place.ts: a menu that does not fit to the right
// of its anchor ends at it).
TEST_F(AppMenuUiTest, ARightAlignedButtonOpensTheMenuAtItsRightEdge) {
  PageAction action;
  action.kind = PageActionKind::kAppMenu;
  action.x = 700;
  action.y = 8;
  action.width = 24;
  action.height = 24;
  action.right = true;
  menu_.OnButtonClick(kShell, action);
  EXPECT_NE(LastMenu().find("\"x\":724,\"y\":34"), std::string::npos)
      << LastMenu();
  // The button's box is still the button's own (an extension the menu runs
  // anchors at it).
  EXPECT_EQ(menu_.Button(kShell).x, 700);
  EXPECT_EQ(menu_.Button(kShell).width, 24);
}

TEST_F(AppMenuUiTest, ANormalWindowListsItsSpacesHistoryAndProfiles) {
  Click();
  EXPECT_TRUE(Lists(app_menu_id::kSpaces));
  EXPECT_TRUE(Lists("space:s2"));
  EXPECT_TRUE(Lists(ClosedTabItemId(7)));
  EXPECT_TRUE(Lists(VisitedItemId(0)));
  EXPECT_TRUE(Lists(DeleteProfileItemId("p2")));
  EXPECT_EQ(host_.tabs.CountCalls("search"), 1);
  EXPECT_EQ(host_.visited_reads, (std::vector<int64_t>{kBrowser}));
}

// The row's tick and grey are the host's answer when the menu
// opens, and a choice comes back as a toggle, run by the controller.
TEST_F(AppMenuUiTest, TheAgentAutoviewRowShowsWhatTheHostAnswers) {
  host_.autoview_menu = {true, true};
  Click();
  const std::string menu = LastMenu();
  const std::string row = OverlayMenuRow(menu, "app_agent_autoview");
  ASSERT_FALSE(row.empty()) << menu;
  EXPECT_NE(row.find("\"checked\":true"), std::string::npos) << row;
  EXPECT_EQ(row.find("\"enabled\":false"), std::string::npos) << row;
}

// The row's enabled state is the host's answer when the menu opens.
TEST_F(AppMenuUiTest, TheSplitWithNewTabRowFollowsTheHost) {
  const auto row = [&] {
    const std::string menu = LastMenu();
    const std::string found = OverlayMenuRow(menu, "app_split_with_new_tab");
    EXPECT_FALSE(found.empty()) << menu;
    return found;
  };
  Click();
  EXPECT_NE(row().find("\"enabled\":false"), std::string::npos);
  host_.can_split.insert(kShell);
  Click();
  EXPECT_EQ(row().find("\"enabled\":false"), std::string::npos);
}

TEST_F(AppMenuUiTest, TheAgentAutoviewRowIsGreyWhenTheHostSaysSo) {
  host_.autoview_menu = {false, false};
  Click();
  const std::string menu = LastMenu();
  const std::string row = OverlayMenuRow(menu, "app_agent_autoview");
  ASSERT_FALSE(row.empty()) << menu;
  EXPECT_NE(row.find("\"enabled\":false"), std::string::npos) << row;
  EXPECT_EQ(row.find("\"checked\":true"), std::string::npos) << row;
}

TEST_F(AppMenuUiTest, ChoosingAgentAutoviewComesBackAsAToggle) {
  host_.autoview_menu = {false, true};
  Click();
  Choose(app_menu_id::kAgentAutoview);
  EXPECT_EQ(Ran().kind, Kind::kToggleAgentAutoview);
}

TEST_F(AppMenuUiTest, AWindowThatTakesNoPartInSpacesListsNoSpaceRows) {
  host_.no_spaces.insert(kShell);
  Click();
  ASSERT_FALSE(LastMenu().empty());
  EXPECT_FALSE(Lists(app_menu_id::kSpaces));
  EXPECT_FALSE(Lists("space:s2"));
}

TEST_F(AppMenuUiTest, AWindowThatKeepsNoProfileDataReadsNoHistory) {
  host_.keeps_no_data.insert(kShell);
  Click();
  ASSERT_FALSE(LastMenu().empty());
  EXPECT_EQ(host_.tabs.CountCalls("search"), 0);
  EXPECT_TRUE(host_.visited_reads.empty());
  EXPECT_FALSE(Lists(ClosedTabItemId(7)));
  EXPECT_FALSE(Lists(VisitedItemId(0)));
}

// The menu asks the host which Peek the window shows when it opens:
// the Reader row is disabled while one shows.
TEST_F(AppMenuUiTest, TheReaderRowIsDisabledWhileAPeekShows) {
  const auto reader = [&] {
    const std::string menu = LastMenu();
    const std::string found = OverlayMenuRow(menu, "app_toggle_reader");
    EXPECT_FALSE(found.empty()) << menu;
    return found;
  };
  Click();
  EXPECT_EQ(reader().find("\"enabled\":false"), std::string::npos);
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  host_.shown_peek[kShell] = 900;
  Click();
  EXPECT_NE(reader().find("\"enabled\":false"), std::string::npos);
}

// An empty window (placeholder mode): the page commands are listed disabled
// (Mac AppController+Menu.swift:3559-3587, app_menu.h BuildAppMenu).
TEST_F(AppMenuUiTest, APlaceholderWindowListsThePageCommandsDisabled) {
  const auto enabled = [&] {
    const std::string row = OverlayMenuRow(LastMenu(), app_menu_id::kPrint);
    EXPECT_FALSE(row.empty());
    return row.find("\"enabled\":false") == std::string::npos;
  };
  Click();
  EXPECT_TRUE(enabled());
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  host_.placeholder.insert(kShell);
  Click();
  EXPECT_FALSE(enabled());
}

TEST_F(AppMenuUiTest, AClientRowCarriesTheWindowsPlaceholderMode) {
  Click();
  Choose(app_menu_id::kNewTab);
  EXPECT_FALSE(Ran().placeholder);
  host_.menu_commands.clear();
  host_.placeholder.insert(kShell);
  Click();
  Choose(app_menu_id::kNewTab, 2);
  const MenuCommand command = Ran();
  EXPECT_EQ(command.kind, Kind::kKey);
  EXPECT_EQ(command.command, Command::kNewTab);
  EXPECT_EQ(command.browser, kBrowser);
  EXPECT_TRUE(command.placeholder);
}

// One row of each kind, and what it decodes into.
TEST_F(AppMenuUiTest, EachKindOfRowDecodesIntoItsCommand) {
  host_.extensions[kBrowser] = {ExtensionItem{}};
  host_.extensions[kBrowser][0].id = "abcdefghijklmnopabcdefghijklmnop";
  host_.extensions[kBrowser][0].name = "Alpha";
  const struct {
    std::string row;
    Kind kind;
    std::function<bool(const MenuCommand&)> fields;
  } rows[] = {
      {"new_space", Kind::kNewSpace, nullptr},
      {"space:s2", Kind::kSelectSpace,
       [](const MenuCommand& c) { return c.space == "s2"; }},
      {"rename_space", Kind::kRenameSpace,
       [](const MenuCommand& c) { return c.space == "s1"; }},
      {"change_icon", Kind::kChangeIcon, nullptr},
      {"edit_theme", Kind::kEditTheme, nullptr},
      {"delete_space", Kind::kDeleteSpace,
       [](const MenuCommand& c) { return c.space == "s1"; }},
      {"new_profile", Kind::kNewProfile, nullptr},
      {DeleteProfileItemId("p2"), Kind::kDeleteProfile,
       [](const MenuCommand& c) { return c.profile == "p2"; }},
      {ClosedTabItemId(7), Kind::kReopenClosedTab,
       [](const MenuCommand& c) {
         return c.browser == kBrowser && c.session == 7;
       }},
      {VisitedItemId(0), Kind::kOpenVisited,
       [](const MenuCommand& c) {
         return c.browser == kBrowser && c.url == "https://v0/";
       }},
      {"app_extension:abcdefghijklmnopabcdefghijklmnop", Kind::kRunExtension,
       [](const MenuCommand& c) {
         return c.browser == kBrowser &&
                c.extension == "abcdefghijklmnopabcdefghijklmnop";
       }},
      {app_menu_id::kManageExtensions, Kind::kOpenInNewTab,
       [](const MenuCommand& c) { return c.url == "chrome://extensions"; }},
      {app_menu_id::kPrint, Kind::kChromium,
       [](const MenuCommand& c) {
         return c.browser == kBrowser && c.idc == 35003;
       }},
      {app_menu_id::kDownloads, Kind::kKey,
       [](const MenuCommand& c) {
         return c.browser == kBrowser && c.command == Command::kShowDownloads;
       }},
  };
  int turn = 0;
  for (const auto& row : rows) {
    host_.menu_commands.clear();
    Click();
    ASSERT_TRUE(Lists(row.row)) << row.row;
    Choose(row.row, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.row;
    if (row.fields) {
      EXPECT_TRUE(row.fields(command)) << row.row;
    }
  }
}

// Every row of the built menu (client/app_menu.cc) that can be chosen runs
// exactly one command; only the headings and the empty-list line run none.
TEST_F(AppMenuUiTest, EveryChoosableRowOfTheMenuRunsOneCommand) {
  Click();
  std::vector<std::string> ids;
  std::function<void(const std::vector<MenuItem>&)> walk =
      [&](const std::vector<MenuItem>& items) {
        for (const MenuItem& item : items) {
          if (!item.submenu.empty()) {
            walk(item.submenu);
          } else if (!item.separator && !item.id.empty()) {
            ids.push_back(item.id);
          }
        }
      };
  SpacesMenuState spaces{host_.space_list, "s1", host_.profiles};
  walk(BuildAppMenu(host_.commands, kBrowser, false, 0, 0,
                    {ClosedTab{7, "Seven", "https://seven/"}},
                    {VisitedPage{"V0", "https://v0/"}}, spaces)
           .items);
  ASSERT_GT(ids.size(), 30U);
  const std::set<std::string> none = {app_menu_id::kHistoryClosedHeading,
                                      app_menu_id::kHistoryVisitedHeading};
  int turn = 1;
  size_t chosen = 0;
  for (const std::string& id : ids) {
    host_.menu_commands.clear();
    Choose(id, turn);
    if (host_.Overlay().ModalOpen(kShell)) {
      continue;  // Not choosable (the overlay keeps the menu).
    }
    ++chosen;
    EXPECT_EQ(host_.menu_commands.size(), none.count(id) ? 0U : 1U) << id;
    Click();
    ++turn;
  }
  EXPECT_GT(chosen, 30U);
}

TEST_F(AppMenuUiTest, ARowActsOnWhatTheMenuListedWhenItOpened) {
  Click();
  // The history changes while the menu is open: the rows are what it listed.
  host_.tabs.search_json[kBrowser] = R"j({"recentlyClosed":[]})j";
  host_.visited_json[kBrowser] = R"j([{"url":"https://new/","title":"N"}])j";
  Choose(VisitedItemId(0));
  EXPECT_EQ(Ran().url, "https://v0/");
  host_.menu_commands.clear();
  Click();
  // Now nothing is closed: the menu lists no closed row, choosing one does
  // nothing.
  EXPECT_FALSE(Lists(ClosedTabItemId(7)));
  Choose(ClosedTabItemId(7), 2);
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(AppMenuUiTest, TheSpaceIsReadAfterTheHistoryCalls) {
  // As before the module: the Space the rows act on is asked after the
  // history reads, which may re-enter.
  host_.on_visited_read = [this] {
    host_.current_spaces[kShell] = {"s2", "Default"};
  };
  Click();
  Choose("rename_space");
  EXPECT_EQ(Ran().space, "s2");
}

TEST_F(AppMenuUiTest, AChoiceAfterTheWindowWentRunsNothing) {
  Click();
  host_.presented.erase(kShell);
  Choose(app_menu_id::kPrint);
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(AppMenuUiTest, AChoiceAfterAnotherBrowserIsPresentedNamesTheListedOne) {
  // The controller checks, when it runs, that the window still holds it.
  Click();
  host_.presented[kShell] = 200;
  Choose(app_menu_id::kPrint);
  EXPECT_EQ(Ran().browser, kBrowser);
}

TEST_F(AppMenuUiTest, TheButtonsBoxIsTheWindowsAndGoesWithIt) {
  menu_.SetButton(kShell, {1, 2, 3, 4});
  EXPECT_EQ(menu_.Button(kShell).width, 3);
  EXPECT_EQ(menu_.Button(kShell + 1).width, 0);
  menu_.SetButton(kShell + 1, {1, 2, 3, 4});  // Not a window: not kept.
  EXPECT_EQ(menu_.Button(kShell + 1).width, 0);
  host_.presented.erase(kShell);
  menu_.ForgetWindow(kShell);
  EXPECT_EQ(menu_.Button(kShell).width, 0);
  host_.presented[kShell] = kBrowser;
  EXPECT_EQ(menu_.Button(kShell).width, 0);
}

TEST_F(AppMenuUiTest, WithoutCommandsTheBoxIsKeptAndNoMenuOpens) {
  FakeOverlayPort port;
  class NoCommands : public FakeFeatureHost {
   public:
    using FakeFeatureHost::FakeFeatureHost;
    CommandHost* Commands() override { return nullptr; }
  } host(&port);
  host.presented[kShell] = kBrowser;
  host.Overlay().OnOverlayReady(kShell);
  AppMenuUi menu(host);
  PageAction action;
  action.x = 5;
  action.width = 24;
  action.height = 24;
  menu.OnButtonClick(kShell, action);
  EXPECT_EQ(menu.Button(kShell).x, 5);
  EXPECT_FALSE(host.Overlay().ModalOpen(kShell));
}

// The profile button's click, its box 24
// square at (8, 660) in the client area.
void ClickProfile(AppMenuUi* menu) {
  PageAction action;
  action.kind = PageActionKind::kProfileMenu;
  action.x = 8;
  action.y = 660;
  action.width = 24;
  action.height = 24;
  menu->OnProfileButtonClick(kShell, action);
}

// Mac ProfileButton.swift:105-107: left edge on the button's, 5 above it
// (the page flips the menu above its anchor).
TEST_F(AppMenuUiTest, TheProfileMenuIsAnchoredFiveAboveTheButton) {
  ClickProfile(&menu_);
  EXPECT_NE(LastMenu().find("\"x\":8,\"y\":655"), std::string::npos)
      << LastMenu();
  EXPECT_TRUE(Lists("app_download_list"));
  // Not the "..." button: its box is not touched.
  EXPECT_EQ(menu_.Button(kShell).width, 0);
  // Nothing of the "..." menu's reads: it lists no history.
  EXPECT_EQ(host_.tabs.CountCalls("search"), 0);
}

TEST_F(AppMenuUiTest, EachProfileMenuRowComesBackAsItsCommand) {
  int turn = 1;
  const auto choose = [&](const std::string& id) {
    host_.menu_commands.clear();
    ClickProfile(&menu_);
    Choose(id, turn++);
    return Ran();
  };
  MenuCommand ran = choose("app_download_list");
  EXPECT_EQ(Kind::kKey, ran.kind);
  EXPECT_EQ(Command::kShowDownloads, ran.command);
  EXPECT_EQ(kBrowser, ran.browser);
  ran = choose(app_menu_id::kManageExtensions);
  EXPECT_EQ(Kind::kOpenInNewTab, ran.kind);
  EXPECT_EQ("chrome://extensions", ran.url);
  ran = choose(app_menu_id::kNewTab);
  EXPECT_EQ(Kind::kKey, ran.kind);
  EXPECT_EQ(Command::kNewTab, ran.command);
  EXPECT_EQ(kBrowser, ran.browser);
  EXPECT_EQ(Command::kNewIncognitoSpace,
            choose(app_menu_id::kNewIncognitoSpace).command);
  EXPECT_EQ(Command::kNewIncognitoWindow,
            choose(app_menu_id::kNewIncognitoWindow).command);
  EXPECT_EQ(Command::kOpenSettings, choose(app_menu_id::kSettings).command);
}

TEST_F(AppMenuUiTest, APlaceholderWindowsRowsSayTheyAreOnAPlaceholder) {
  host_.placeholder.insert(kShell);
  ClickProfile(&menu_);
  Choose(app_menu_id::kNewTab);
  EXPECT_TRUE(Ran().placeholder);
}

// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have.
#if !defined(PHI_OSS_BUILD)
// Mac AppController+Menu.swift:2472-2482:
// a guest's menu ends with "Sign in", which comes back as its own command;
// a signed-in user's has no such row.
TEST_F(AppMenuUiTest, AGuestsProfileMenuEndsWithSignIn) {
  host_.footer_buttons.signed_in = false;
  ClickProfile(&menu_);
  const std::string menu = LastMenu();
  const size_t settings = menu.find("\"id\":\"app_settings\"");
  const size_t sign_in = menu.find("\"id\":\"app_sign_in\"");
  ASSERT_NE(sign_in, std::string::npos) << menu;
  EXPECT_LT(settings, sign_in);
  EXPECT_EQ(menu.find("\"id\":", sign_in + 1), std::string::npos)
      << "Sign in is the last row: " << menu;
  Choose(app_menu_id::kSignIn);
  EXPECT_EQ(Kind::kSignIn, Ran().kind);
}
#endif  // !defined(PHI_OSS_BUILD)

#if defined(PHI_OSS_BUILD)
// A build without sign-in offers its guest no "Sign in" (Mac
// AppController+Menu.swift:2470: only while supportsAuthentication); the
// menu ends with Settings.
TEST_F(AppMenuUiTest, ABuildWithoutSignInOffersItsGuestNoSignIn) {
  host_.footer_buttons.signed_in = false;
  ClickProfile(&menu_);
  const std::string menu = LastMenu();
  EXPECT_FALSE(Lists(app_menu_id::kSignIn)) << menu;
  const size_t settings = menu.find("\"id\":\"app_settings\"");
  ASSERT_NE(settings, std::string::npos) << menu;
  EXPECT_EQ(menu.find("\"id\":", settings + 1), std::string::npos)
      << "Settings is the last row: " << menu;
}
#endif  // defined(PHI_OSS_BUILD)

TEST_F(AppMenuUiTest, ASignedInUsersProfileMenuHasNoSignIn) {
  host_.footer_buttons.signed_in = true;
  ClickProfile(&menu_);
  EXPECT_FALSE(Lists(app_menu_id::kSignIn)) << LastMenu();
}

// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have.
#if !defined(PHI_OSS_BUILD)
// Mac greys only New Tab and the Tab, Bookmarks and History menus while the
// agent controls the Space (AppController+Menu.swift:3606-3609); Sign in is
// validated on the sign-in state alone (:4002-4004).
TEST_F(AppMenuUiTest, SignInStaysOnWhileTheAgentControlsTheSpace) {
  host_.agent_locked.insert(kShell);
  ClickProfile(&menu_);
  const std::string menu = LastMenu();
  const std::string row = OverlayMenuRow(menu, "app_sign_in");
  ASSERT_FALSE(row.empty()) << menu;
  EXPECT_EQ(row.find("\"enabled\":false"), std::string::npos) << menu;
}
#endif  // !defined(PHI_OSS_BUILD)

// As the "..." menu while the agent controls the Space:
// agent_lock.cc keeps the window's own rows only.
TEST_F(AppMenuUiTest, ALockedAgentSpaceGreysTheProfileMenuAsTheAppMenu) {
  host_.agent_locked.insert(kShell);
  ClickProfile(&menu_);
  const auto off = [&](const std::string& id) {
    const std::string menu = LastMenu();
    const std::string row = OverlayMenuRow(menu, id);
    EXPECT_FALSE(row.empty()) << menu;
    return row.find("\"enabled\":false") != std::string::npos;
  };
  EXPECT_TRUE(off("app_download_list"));
  EXPECT_TRUE(off(app_menu_id::kManageExtensions));
  EXPECT_TRUE(off(app_menu_id::kNewTab));
  EXPECT_FALSE(off(app_menu_id::kNewIncognitoSpace));
  EXPECT_FALSE(off(app_menu_id::kNewIncognitoWindow));
  EXPECT_FALSE(off(app_menu_id::kSettings));
}

// As the "..." menu's rows in these states: none of its filters reaches
// these commands, so every row is on (guard test).
TEST_F(AppMenuUiTest, TheProfileMenuIsWhollyOnInTheOtherWindowStates) {
  const auto all_on = [&] {
    ClickProfile(&menu_);
    const std::string menu = LastMenu();
    EXPECT_NE(menu.find("app_download_list"), std::string::npos) << menu;
    EXPECT_EQ(menu.find("\"enabled\":false"), std::string::npos) << menu;
  };
  host_.placeholder.insert(kShell);
  all_on();
  host_.placeholder.clear();
  host_.no_spaces.insert(kShell);  // An incognito window.
  host_.keeps_no_data.insert(kShell);
  all_on();
  host_.no_spaces.clear();
  host_.keeps_no_data.clear();
  host_.current_spaces[kShell] = {"space.incognito.1", "Default"};
  all_on();
  host_.current_spaces[kShell] = {"agentspace-1", "Default"};  // The user's.
  all_on();
}

// A second press on the button lands on the menu's backdrop (the menu covers
// the window): the page dismisses it, nothing runs, and the next click opens
// it again (guard test).
TEST_F(AppMenuUiTest, ADismissedProfileMenuRunsNothingAndOpensAgain) {
  ClickProfile(&menu_);
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"outside"})");
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
  EXPECT_TRUE(host_.menu_commands.empty());
  ClickProfile(&menu_);
  EXPECT_TRUE(host_.Overlay().MenuOpen(kShell));
}

}  // namespace
}  // namespace phi_client
