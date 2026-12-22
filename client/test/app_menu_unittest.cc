// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The "..." app menu as data and its dispatcher.

#include "client/app_menu.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_autoview.h"
#include "client/extension_list.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/recent_history.h"
#include "client/shortcut_table.h"
#include "client/space_model.h"
#include "client/test/fake_command_host.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The default table (no override, no row of Chromium's).
bool MapChord(int32_t vk, uint32_t modifiers, KeyCommand* out) {
  return ShortcutTable().MapChord(vk, modifiers, out);
}

// Chromium command ids, written out from chrome/app/chrome_command_ids.h.
constexpr int kPrint = 35003;
constexpr int kFind = 37000;
constexpr int kZoomPlus = 38001;
constexpr int kZoomNormal = 38002;
constexpr int kZoomMinus = 38003;
constexpr int kDevTools = 40004;
constexpr int kTaskManager = 40006;
constexpr int kShowHistory = 40010;
constexpr int kViewSource = 35002;
constexpr int kSavePage = 35004;

const MenuItem* FindById(const std::vector<MenuItem>& items,
                         const std::string& id) {
  for (const MenuItem& item : items) {
    if (item.id == id) {
      return &item;
    }
    if (const MenuItem* inner = FindById(item.submenu, id)) {
      return inner;
    }
  }
  return nullptr;
}

const MenuItem* FindByLabel(const std::vector<MenuItem>& items,
                            const std::string& label) {
  for (const MenuItem& item : items) {
    if (item.label == label) {
      return &item;
    }
  }
  return nullptr;
}

std::vector<std::string> Labels(const std::vector<MenuItem>& items) {
  std::vector<std::string> labels;
  labels.reserve(items.size());
  for (const MenuItem& item : items) {
    labels.push_back(item.separator ? "-" : item.label);
  }
  return labels;
}

void CollectIds(const std::vector<MenuItem>& items,
                std::vector<std::string>* ids) {
  for (const MenuItem& item : items) {
    if (!item.separator) {
      ids->push_back(item.id);
    }
    CollectIds(item.submenu, ids);
  }
}

// "Layout Mode" is a submenu right before More Tools (Windows' place,
// phi_app_menu.cc:261-262), with Balanced then Performance (Mac's order,
// AppController+Menu.swift:508-531; Comfortable is not built), the current
// mode ticked. Mac's rows have no key equivalent. The labels are the i18n
// catalog's (Mac keys app.viewMenu.layoutModeSectionTitle,
// settings.general.layoutMode.*Option).
TEST(AppMenuTest, LayoutModeSubmenuTicksTheCurrentMode) {
  FakeCommandHost host;
  for (LayoutMode mode : {LayoutMode::kPerformance, LayoutMode::kBalanced}) {
    const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {},
                                       {}, false, false, 0, mode);
    const MenuItem* layout = FindByLabel(menu.items, "Layout Mode");
    ASSERT_NE(nullptr, layout);
    EXPECT_EQ(app_menu_id::kLayoutMode, layout->id);
    EXPECT_EQ((std::vector<std::string>{"Balanced", "Performance"}),
              Labels(layout->submenu));
    const MenuItem& balanced = layout->submenu[0];
    const MenuItem& performance = layout->submenu[1];
    EXPECT_EQ(app_menu_id::kLayoutBalanced, balanced.id);
    EXPECT_EQ(app_menu_id::kLayoutPerformance, performance.id);
    EXPECT_EQ(mode == LayoutMode::kBalanced, balanced.checked);
    EXPECT_EQ(mode == LayoutMode::kPerformance, performance.checked);
    EXPECT_TRUE(balanced.enabled);
    EXPECT_TRUE(performance.enabled);
    EXPECT_TRUE(balanced.shortcut.empty());
    EXPECT_TRUE(performance.shortcut.empty());
    // Right before More Tools, but for Toggle Sidebar between them
    // (Mac's View order, AppController+Menu.swift:508-560).
    for (size_t i = 0; i < menu.items.size(); ++i) {
      if (menu.items[i].id == app_menu_id::kMoreTools) {
        ASSERT_GT(i, 1u);
        EXPECT_EQ(app_menu_id::kToggleSidebar, menu.items[i - 1].id);
        EXPECT_EQ(app_menu_id::kLayoutMode, menu.items[i - 2].id);
      }
    }
  }
}

// Mac's View rows are not in the placeholder-disabled list
// (AppController+Menu.swift:3588-3605): on with no window and in a
// placeholder Phi window.
TEST(AppMenuTest, LayoutModeRowsAreEnabledWithoutAWindowOrAPage) {
  FakeCommandHost host;
  for (int64_t window : {int64_t{0}, int64_t{100}}) {
    for (bool placeholder : {false, true}) {
      const MenuSpec menu = BuildAppMenu(host, window, placeholder, 0, 0);
      const MenuItem* layout = FindById(menu.items, app_menu_id::kLayoutMode);
      ASSERT_NE(nullptr, layout);
      EXPECT_TRUE(layout->enabled);
      for (const MenuItem& row : layout->submenu) {
        EXPECT_TRUE(row.enabled) << row.id;
      }
    }
  }
}

TEST(AppMenuTest, LayoutModeRowsRunTheSetLayoutCommands) {
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kLayoutBalanced, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kSetLayoutBalanced, action.command);
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kLayoutPerformance, &action));
  EXPECT_EQ(Command::kSetLayoutPerformance, action.command);
  EXPECT_FALSE(ResolveAppMenuItem(app_menu_id::kLayoutMode, &action));
}

// Every label of the table is read through the catalog; a key the catalog
// lacks would show as itself, which looks like this.
bool LooksLikeAKey(const std::string& label) {
  static const std::regex kKey("^[a-z][A-Za-z0-9]*(\\.[A-Za-z0-9]+)+$");
  return std::regex_match(label, kKey);
}

void ExpectNoKeyLabel(const std::vector<MenuItem>& items) {
  for (const MenuItem& item : items) {
    EXPECT_FALSE(LooksLikeAKey(item.label)) << item.label;
    ExpectNoKeyLabel(item.submenu);
  }
}

TEST(AppMenuTest, NoLabelOfTheMenuIsACatalogKey) {
  FakeCommandHost host;
  ExpectNoKeyLabel(BuildAppMenu(host, 100, false, 0, 0).items);
  EXPECT_FALSE(LooksLikeAKey("Print\xE2\x80\xA6"));
  EXPECT_TRUE(LooksLikeAKey("linux.appMenu.newTab"));
}

// The root and its submenus, in order; no Downloads, no
// Settings, no incognito, bookmark manager, clear browsing data, sign-out.
TEST(AppMenuTest, RootAndSubmenusAreTheDecidedOnes) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 7, 9);
  EXPECT_EQ(7, menu.x);
  EXPECT_EQ(9, menu.y);
  // Mac: Search Tabs with U+2026 and Bookmark This Tab... (the sources are
  // in client_texts_unittest.cc).
  EXPECT_EQ((std::vector<std::string>{"New Tab",
                                      "Split with New Tab",
                                      "New Window",
                                      "New Incognito Window",
                                      "New Incognito Space",
                                      "Reopen Closed Tab",
                                      "Search Tabs\xE2\x80\xA6",
                                      "-",
                                      "History",
                                      "Bookmark This Tab...",
                                      "Downloads",
                                      "Extensions",
                                      "-",
                                      "Zoom",
                                      "Print\xE2\x80\xA6",
                                      "Find\xE2\x80\xA6",
                                      "Toggle Reader View",
                                      "Layout Mode",
                                      "Toggle Sidebar",
                                      "More Tools",
                                      "-",
                                      "Settings",
                                      "About Phi",
                                      "Quit"}),
            Labels(menu.items));
  EXPECT_EQ((std::vector<std::string>{"Zoom In", "Zoom Out", "Actual Size"}),
            Labels(FindByLabel(menu.items, "Zoom")->submenu));
  EXPECT_EQ((std::vector<std::string>{"Back", "Forward", "-", "Recently Closed",
                                      "-", "Recently Visited", "-",
                                      "Show Full History", "View Archive"}),
            Labels(FindByLabel(menu.items, "History")->submenu));
  EXPECT_EQ((std::vector<std::string>{"Save Page As\xE2\x80\xA6",
                                      "Task Manager", "View Source",
                                      "Developer Tools", "Agent Autoview"}),
            Labels(FindByLabel(menu.items, "More Tools")->submenu));
}

// Mac's View row "Toggle Sidebar" (AppController+Menu.swift:553-560,
// key app.viewMenu.toggleSidebar, Cmd+S as Ctrl+S) right after the layout
// rows (Mac's View order :508-560), no tick (Mac has
// none). Enabled in both layouts, also in an empty window (Mac :3584-3611 does
// not list it).
// It runs what Ctrl+S runs.
TEST(AppMenuTest, SidebarToggleRowFollowsLayoutModeAndIsEnabledInBoth) {
  FakeCommandHost host;
  for (LayoutMode mode : {LayoutMode::kBalanced, LayoutMode::kPerformance}) {
    for (int64_t window : {int64_t{0}, int64_t{100}}) {
      for (bool placeholder : {false, true}) {
        const MenuSpec menu =
            BuildAppMenu(host, window, placeholder, 0, 0, {}, {}, {}, {}, {},
                         false, false, 0, mode);
        const MenuItem* row = FindById(menu.items, app_menu_id::kToggleSidebar);
        ASSERT_NE(nullptr, row);
        EXPECT_EQ("Toggle Sidebar", row->label);
        EXPECT_EQ("Ctrl+S", row->shortcut);
        EXPECT_FALSE(row->checked);
        EXPECT_TRUE(row->enabled);
        for (size_t i = 0; i < menu.items.size(); ++i) {
          if (menu.items[i].id == app_menu_id::kToggleSidebar) {
            ASSERT_GT(i, 0u);
            EXPECT_EQ(app_menu_id::kLayoutMode, menu.items[i - 1].id);
          }
        }
      }
    }
  }
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kToggleSidebar, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kToggleSidebar, action.command);
}

// Reader View: Mac's words and chord (AppController+Menu.
// swift:468-471, Ctrl for Cmd as shortcut_table.cc), Windows' place after Find
// (phi_app_menu.cc:250-252); it runs what Ctrl+Alt+R runs.
TEST(AppMenuTest, ToggleReaderViewFollowsFindAndRunsTheShortcutsCommand) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* row = FindById(menu.items, app_menu_id::kToggleReaderView);
  ASSERT_NE(nullptr, row);
  EXPECT_EQ("Toggle Reader View", row->label);
  EXPECT_EQ("Ctrl+Alt+R", row->shortcut);
  EXPECT_TRUE(row->enabled);
  EXPECT_FALSE(row->checked);
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kToggleReaderView, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kToggleReaderView, action.command);
}

// Mac :3749-3756: ticked while the extension reports Reader active for the
// target tab.
TEST(AppMenuTest, ToggleReaderViewIsTickedWhileReaderIsActive) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {}, {},
                                     false, /*reader_on=*/true);
  const MenuItem* row = FindById(menu.items, app_menu_id::kToggleReaderView);
  ASSERT_NE(nullptr, row);
  EXPECT_TRUE(row->checked);
}

// Mac :3757-3760 greys it only where there is no page to read: an empty
// Phi window has no tab.
TEST(AppMenuTest, ToggleReaderViewNeedsAPage) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, true, 0, 0);
  const MenuItem* row = FindById(menu.items, app_menu_id::kToggleReaderView);
  ASSERT_NE(nullptr, row);
  EXPECT_FALSE(row->enabled);
}

// Mac pageCommandTarget, BrowserState.swift:4851-4870, :4858-4860):
// with a Peek shown, Chromium's page rows are asked of the Peek's Browser,
// the other Chromium rows of the instance; the Reader row is disabled
//.
TEST(AppMenuTest, WithAPeekThePageRowsAreAskedOfItAndReaderIsOff) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {}, {},
                                     false, false, /*peek=*/900);
  const auto asked = [&host](const std::string& call) {
    return std::count(host.calls.begin(), host.calls.end(), call);
  };
  for (const char* idc : {"35003", "37000", "38001", "38002", "38003", "35004",
                          "35002", "40004"}) {
    EXPECT_EQ(asked(std::string("enabled 900 ") + idc), 1) << idc;
    EXPECT_EQ(asked(std::string("enabled 100 ") + idc), 0) << idc;
  }
  EXPECT_EQ(asked("enabled 100 40006"), 1) << "Task Manager: the instance";
  const MenuItem* reader = FindById(menu.items, app_menu_id::kToggleReaderView);
  ASSERT_NE(nullptr, reader);
  EXPECT_FALSE(reader->enabled);
  host.disabled_commands.insert(37000);
  const MenuSpec greyed = BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {},
                                       {}, false, false, 900);
  const MenuItem* find = FindById(greyed.items, app_menu_id::kFind);
  ASSERT_NE(nullptr, find);
  EXPECT_FALSE(find->enabled) << "the Peek's answer";
}

// Windows phi_app_menu.cc:333 (the last row of its Tools submenu)
// and :480-486: ticked while the preference is on, grey while agents are not
// allowed.
TEST(AppMenuTest, AgentAutoviewIsTheRowAfterDeveloperTools) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const std::vector<MenuItem>& tools =
      FindByLabel(menu.items, "More Tools")->submenu;
  ASSERT_GE(tools.size(), 2U);
  EXPECT_EQ("app_dev_tools", tools[tools.size() - 2].id);
  EXPECT_EQ(app_menu_id::kAgentAutoview, tools.back().id);
  EXPECT_EQ("Agent Autoview", tools.back().label);
}

TEST(AppMenuTest, AgentAutoviewIsGreyAndUntickedByDefault) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* row = FindById(menu.items, app_menu_id::kAgentAutoview);
  ASSERT_NE(nullptr, row);
  EXPECT_FALSE(row->enabled);
  EXPECT_FALSE(row->checked);
}

TEST(AppMenuTest, AgentAutoviewIsUsableWhileAgentsAreAllowed) {
  FakeCommandHost host;
  AutoviewMenuState state;
  state.available = true;
  const MenuSpec menu =
      BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {}, state);
  const MenuItem* row = FindById(menu.items, app_menu_id::kAgentAutoview);
  ASSERT_NE(nullptr, row);
  EXPECT_TRUE(row->enabled);
  EXPECT_FALSE(row->checked);
}

TEST(AppMenuTest, AgentAutoviewIsTickedWhileItIsOn) {
  FakeCommandHost host;
  AutoviewMenuState state;
  state.available = true;
  state.on = true;
  const MenuSpec menu =
      BuildAppMenu(host, 100, false, 0, 0, {}, {}, {}, {}, state);
  const MenuItem* row = FindById(menu.items, app_menu_id::kAgentAutoview);
  ASSERT_NE(nullptr, row);
  EXPECT_TRUE(row->checked);
}

// The row is no command of the table: it resolves to nothing.
TEST(AppMenuTest, AgentAutoviewResolvesToNoCommand) {
  AppMenuAction action;
  EXPECT_FALSE(ResolveAppMenuItem(app_menu_id::kAgentAutoview, &action));
}

// An empty Phi window has no page, and the row needs none.
TEST(AppMenuTest, AgentAutoviewNeedsNoPage) {
  FakeCommandHost host;
  AutoviewMenuState state;
  state.available = true;
  const MenuSpec menu =
      BuildAppMenu(host, 0, true, 0, 0, {}, {}, {}, {}, state);
  const MenuItem* row = FindById(menu.items, app_menu_id::kAgentAutoview);
  ASSERT_NE(nullptr, row);
  EXPECT_TRUE(row->enabled);
}

// Windows phi_app_menu.cc:762-769: without extensions the
// submenu is the one "Manage Extensions" row (Mac:
// WebContentAddressBarMenu.swift:100).
TEST(AppMenuTest, WithoutExtensionsTheSubmenuIsManageExtensionsAlone) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* extensions = FindByLabel(menu.items, "Extensions");
  ASSERT_NE(nullptr, extensions);
  EXPECT_EQ((std::vector<std::string>{"Manage Extensions"}),
            Labels(extensions->submenu));
  EXPECT_EQ("app_manage_extensions", extensions->submenu[0].id);
  EXPECT_TRUE(extensions->submenu[0].enabled);
}

ExtensionItem Extension(const char* id,
                        const char* name,
                        bool visible = true,
                        bool enabled = true) {
  ExtensionItem item;
  item.id = id;
  item.name = name;
  item.visible = visible;
  item.enabled = enabled;
  return item;
}

std::vector<MenuItem> ExtensionRowsOf(
    const std::vector<ExtensionItem>& extensions,
    int64_t window_id = 100,
    bool placeholder = false) {
  FakeCommandHost host;
  const MenuSpec menu =
      BuildAppMenu(host, window_id, placeholder, 0, 0, {}, {}, {}, extensions);
  return FindByLabel(menu.items, "Extensions")->submenu;
}

// Windows phi_app_menu.cc:778-801: a separator, then one row per extension.
TEST(AppMenuTest, OneExtensionFollowsManageExtensionsAfterASeparator) {
  const std::vector<MenuItem> rows =
      ExtensionRowsOf({Extension("aaaa", "Alpha")});
  EXPECT_EQ((std::vector<std::string>{"Manage Extensions", "-", "Alpha"}),
            Labels(rows));
  ASSERT_EQ(3u, rows.size());
  EXPECT_EQ("app_extension:aaaa", rows[2].id);
  EXPECT_TRUE(rows[2].enabled);
  // No row of this menu has an icon.
  EXPECT_TRUE(rows[2].icon.empty());
}

// The list's order is kept; an empty name shows the id (Windows :794-797).
TEST(AppMenuTest, SeveralExtensionsKeepTheListsOrderAndNamelessOnesShowTheId) {
  EXPECT_EQ(
      (std::vector<std::string>{"Manage Extensions", "-", "Zulu", "bbbb",
                                "Alpha"}),
      Labels(ExtensionRowsOf({Extension("aaaa", "Zulu"), Extension("bbbb", ""),
                              Extension("cccc", "Alpha")})));
}

// Windows :789-793: a hidden page action has no row, a disabled one a grey
// row.
TEST(AppMenuTest, AHiddenExtensionIsLeftOutAndADisabledOneIsGrey) {
  const std::vector<MenuItem> rows = ExtensionRowsOf(
      {Extension("aaaa", "Hidden", /*visible=*/false),
       Extension("bbbb", "Off", /*visible=*/true, /*enabled=*/false)});
  EXPECT_EQ((std::vector<std::string>{"Manage Extensions", "-", "Off"}),
            Labels(rows));
  ASSERT_EQ(3u, rows.size());
  EXPECT_FALSE(rows[2].enabled);
}

// Choice: with only hidden ones no separator is left dangling (Windows adds it
// whenever the list is not empty, :778).
TEST(AppMenuTest, WithOnlyHiddenExtensionsThereIsNoSeparator) {
  EXPECT_EQ((std::vector<std::string>{"Manage Extensions"}),
            Labels(ExtensionRowsOf(
                {Extension("aaaa", "Hidden", /*visible=*/false)})));
}

// Windows :763-766: Manage Extensions needs a Browser, nothing else; a Browser
// in placeholder mode is one (the row opens a tab, as New Tab does there).
TEST(AppMenuTest, ManageExtensionsNeedsABrowserNotAPage) {
  EXPECT_TRUE(ExtensionRowsOf({}, 100, /*placeholder=*/true)[0].enabled);
  EXPECT_FALSE(ExtensionRowsOf({}, 0)[0].enabled);
}

// An extension's row runs nothing; the
// submenu and Manage Extensions are no command either (the controller opens
// the page).
TEST(AppMenuTest, TheExtensionRowsAreNoCommand) {
  AppMenuAction action;
  EXPECT_FALSE(ResolveAppMenuItem("app_extensions", &action));
  EXPECT_FALSE(ResolveAppMenuItem("app_extension:aaaa", &action));
  EXPECT_FALSE(ResolveAppMenuItem("app_manage_extensions", &action));
}

ClosedTab Closed(int64_t id, const char* title, const char* url) {
  ClosedTab tab;
  tab.session_id = id;
  tab.title = title;
  tab.url = url;
  return tab;
}

// Mac history_menu_bridge.mm:156-203: the recently closed tabs sit
// directly under their heading (no Reopen Closed Tab row in the
// submenu); the heading's text is
// IDS_HISTORY_CLOSED_MAC (generated_resources.grd:16496-16498).
TEST(AppMenuTest,
     TheHistorySubmenuListsTheRecentlyClosedTabsUnderTheirHeading) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0,
                                     {Closed(56, "Alpha", "https://a.example/"),
                                      Closed(57, "", "https://b.example/x")});
  const std::vector<MenuItem>& history =
      FindByLabel(menu.items, "History")->submenu;
  EXPECT_EQ((std::vector<std::string>{"Back", "Forward", "-", "Recently Closed",
                                      "Alpha", "https://b.example/x", "-",
                                      "Recently Visited", "-",
                                      "Show Full History", "View Archive"}),
            Labels(history));
  const MenuItem* heading = FindByLabel(history, "Recently Closed");
  EXPECT_FALSE(heading->enabled);
  EXPECT_TRUE(heading->page_url.empty());
  const MenuItem* alpha = FindByLabel(history, "Alpha");
  EXPECT_EQ("app_closed:56", alpha->id);
  EXPECT_EQ("https://a.example/", alpha->page_url);
  // Mac: "<title>\n<url>" (history_menu_bridge.mm:327-331).
  EXPECT_EQ("Alpha\nhttps://a.example/", alpha->tooltip);
  EXPECT_TRUE(alpha->enabled);
  const MenuItem* untitled = FindById(history, "app_closed:57");
  ASSERT_NE(nullptr, untitled);
  EXPECT_EQ("https://b.example/x", untitled->label);
  EXPECT_EQ("\nhttps://b.example/x", untitled->tooltip);
}

VisitedPage Visited(const char* title, const char* url) {
  VisitedPage page;
  page.title = title;
  page.url = url;
  return page;
}

// Mac history_menu_bridge.mm:595-626: the visited pages sit under
// their heading, IDS_HISTORY_VISITED_MAC (generated_resources.grd:16493-16495),
// between the recently closed section and Show Full History; a row is built
// as a closed row is (title, URL when none, favicon, tooltip, elided).
TEST(AppMenuTest,
     TheHistorySubmenuListsTheRecentlyVisitedPagesUnderTheirHeading) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0, {},
                                     {Visited("Alpha", "https://a.example/"),
                                      Visited("", "https://b.example/x")});
  const std::vector<MenuItem>& history =
      FindByLabel(menu.items, "History")->submenu;
  EXPECT_EQ((std::vector<std::string>{"Back", "Forward", "-", "Recently Closed",
                                      "-", "Recently Visited", "Alpha",
                                      "https://b.example/x", "-",
                                      "Show Full History", "View Archive"}),
            Labels(history));
  const MenuItem* heading = FindByLabel(history, "Recently Visited");
  EXPECT_FALSE(heading->enabled);
  EXPECT_TRUE(heading->page_url.empty());
  const MenuItem* alpha = FindById(history, "app_visited:0");
  ASSERT_NE(nullptr, alpha);
  EXPECT_EQ("Alpha", alpha->label);
  EXPECT_EQ("https://a.example/", alpha->page_url);
  EXPECT_EQ("Alpha\nhttps://a.example/", alpha->tooltip);
  EXPECT_TRUE(alpha->enabled);
  EXPECT_EQ("https://b.example/x", FindById(history, "app_visited:1")->label);
}

TEST(AppMenuTest, ALongVisitedTitleIsShortenedAndWithoutAnInstanceRowsAreGrey) {
  FakeCommandHost host;
  const std::string title = std::string(40, 'a') + std::string(40, 'z');
  const MenuSpec menu =
      BuildAppMenu(host, 0, false, 0, 0, {}, {Visited(title.c_str(), "u://x")});
  const MenuItem* row = FindById(menu.items, "app_visited:0");
  ASSERT_NE(nullptr, row);
  EXPECT_EQ(ElideMiddle(title), row->label);
  EXPECT_EQ(title + "\nu://x", row->tooltip);
  EXPECT_FALSE(row->enabled);
}

TEST(AppMenuTest, VisitedRowIdsRoundTripAndOnlyTheirOwnFormIsRead) {
  size_t index = 99;
  EXPECT_TRUE(ParseVisitedItemId(VisitedItemId(14), &index));
  EXPECT_EQ(14u, index);
  EXPECT_TRUE(ParseVisitedItemId("app_visited:0", &index));
  EXPECT_EQ(0u, index);
  for (const char* id : {"", "app_visited:", "app_visited:-1", "app_visited:5x",
                         "app_visited: 5", "app_visited:99999999999999999999",
                         "visited:5", "app_closed:5", "app_history_visited"}) {
    EXPECT_FALSE(ParseVisitedItemId(id, &index)) << id;
  }
}

TEST(AppMenuTest, TheVisitedHeadingIsNoCommand) {
  AppMenuAction action;
  EXPECT_FALSE(
      ResolveAppMenuItem(app_menu_id::kHistoryVisitedHeading, &action));
}

TEST(AppMenuTest, ALongClosedTitleIsShortenedInTheMiddleButItsTooltipIsWhole) {
  FakeCommandHost host;
  const std::string title = std::string(40, 'a') + std::string(40, 'z');
  const MenuSpec menu =
      BuildAppMenu(host, 100, false, 0, 0, {Closed(5, title.c_str(), "u://x")});
  const MenuItem* row = FindById(menu.items, "app_closed:5");
  ASSERT_NE(nullptr, row);
  EXPECT_EQ(ElideMiddle(title), row->label);
  EXPECT_NE(title, row->label);
  EXPECT_EQ(title + "\nu://x", row->tooltip);
}

TEST(AppMenuTest, WithoutAnInstanceTheClosedRowsCannotBeChosen) {
  FakeCommandHost host;
  const MenuSpec menu =
      BuildAppMenu(host, 0, false, 0, 0, {Closed(5, "A", "u://x")});
  EXPECT_FALSE(FindById(menu.items, "app_closed:5")->enabled);
}

TEST(AppMenuTest, ClosedRowIdsRoundTripAndOnlyTheirOwnFormIsRead) {
  int64_t session = 0;
  EXPECT_TRUE(ParseClosedTabItemId("app_closed:56", &session));
  EXPECT_EQ(56, session);
  EXPECT_TRUE(ParseClosedTabItemId(ClosedTabItemId(902051744), &session));
  EXPECT_EQ(902051744, session);
  for (const char* id :
       {"", "app_closed:", "app_closed:0", "app_closed:-1", "app_closed:5x",
        "app_closed: 5", "app_closed:99999999999999999999", "closed:5",
        "app_history", "app_closed_header"}) {
    EXPECT_FALSE(ParseClosedTabItemId(id, &session)) << id;
  }
}

TEST(AppMenuTest, TheClosedHeadingIsNoCommand) {
  AppMenuAction action;
  EXPECT_FALSE(ResolveAppMenuItem(app_menu_id::kHistoryClosedHeading, &action));
}

TEST(AppMenuTest, IdsAreUniqueAndNonEmpty) {
  FakeCommandHost host;
  std::vector<std::string> ids;
  CollectIds(BuildAppMenu(host, 100, false, 0, 0).items, &ids);
  EXPECT_FALSE(ids.empty());
  EXPECT_EQ(ids.size(), std::set<std::string>(ids.begin(), ids.end()).size());
  for (const std::string& id : ids) {
    EXPECT_FALSE(id.empty());
  }
}

// A client command's label is the default chord of shortcut_table.cc; the
// Chromium ones are Chromium's own accelerators (a probe pressed each).
TEST(AppMenuTest, ShortcutLabelsMatchTheKeyTable) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  struct Want {
    const char* id;
    const char* shortcut;
  };
  const Want want[] = {
      {app_menu_id::kNewTab, "Ctrl+T"},
      {app_menu_id::kSplitWithNewTab, "Ctrl+Shift+\\"},
      {app_menu_id::kNewWindow, "Ctrl+N"},
      {app_menu_id::kNewIncognitoWindow, "Ctrl+Shift+N"},
      {app_menu_id::kReopenClosedTab, "Ctrl+Shift+T"},
      // Tab search: Mac's Tab menu row (main_menu_builder.mm:614-615,
      // IDS_SEARCH_TABS "Search Tabs...").
      {app_menu_id::kSearchTabs, "Ctrl+Shift+A"},
      {app_menu_id::kBookmarkTab, "Ctrl+D"},
      {app_menu_id::kQuit, "Ctrl+Q"},
      {app_menu_id::kSettings, "Ctrl+,"},
      {app_menu_id::kBack, "Alt+Left"},
      {app_menu_id::kForward, "Alt+Right"},
      {app_menu_id::kPrint, "Ctrl+P"},
      {app_menu_id::kFind, "Ctrl+F"},
      {app_menu_id::kZoomIn, "Ctrl+="},
      {app_menu_id::kZoomOut, "Ctrl+-"},
      {app_menu_id::kZoomReset, "Ctrl+0"},
      {app_menu_id::kShowHistory, "Ctrl+H"},
      // Ctrl+S is Toggle Sidebar now; Chromium's Save
      // Page As keeps no chord of its own here.
      {app_menu_id::kSavePage, ""},
      {app_menu_id::kTaskManager, "Shift+Esc"},
      {app_menu_id::kViewSource, "Ctrl+U"},
      {app_menu_id::kDevTools, "Ctrl+Shift+I"},
  };
  for (const Want& w : want) {
    const MenuItem* item = FindById(menu.items, w.id);
    ASSERT_NE(nullptr, item) << w.id;
    EXPECT_EQ(w.shortcut, item->shortcut) << w.id;
  }
}

void BuildAndExpectLabel(const char* id, const std::string& want) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* item = FindById(menu.items, id);
  ASSERT_NE(nullptr, item) << id;
  EXPECT_EQ(want, item->shortcut) << id;
}

// "Ctrl+Shift+T" from a chord, the way the menu writes it.
std::string ChordLabel(int32_t vk, uint32_t mods) {
  std::string label;
  if (mods & phi_framework::kShellKeyCtrl)
    label += "Ctrl+";
  if (mods & phi_framework::kShellKeyAlt)
    label += "Alt+";
  if (mods & phi_framework::kShellKeyShift)
    label += "Shift+";
  if (vk == kVkLeft)
    return label + "Left";
  if (vk == kVkRight)
    return label + "Right";
  if (vk == kVkOemComma)
    return label + ",";
  if (vk == kVkOem5)
    return label + "\\";
  return label + static_cast<char>(vk);
}

// Every client-command row's label is a chord MapChord knows, for that
// command.
TEST(AppMenuTest, ClientCommandLabelsAreInTheKeyTable) {
  const struct {
    const char* id;
    int32_t vk;
    uint32_t mods;
    Command command;
  } rows[] = {
      {app_menu_id::kNewTab, 'T', phi_framework::kShellKeyCtrl,
       Command::kNewTab},
      {app_menu_id::kNewWindow, 'N', phi_framework::kShellKeyCtrl,
       Command::kNewWindow},
      {app_menu_id::kNewIncognitoWindow, 'N',
       phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift,
       Command::kNewIncognitoWindow},
      {app_menu_id::kSplitWithNewTab, kVkOem5,
       phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift,
       Command::kSplitWithNewTab},
      {app_menu_id::kReopenClosedTab, 'T',
       phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift,
       Command::kReopenClosedTab},
      {app_menu_id::kSearchTabs, 'A',
       phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift,
       Command::kTabSearch},
      {app_menu_id::kBookmarkTab, 'D', phi_framework::kShellKeyCtrl,
       Command::kBookmarkTab},
      {app_menu_id::kQuit, 'Q', phi_framework::kShellKeyCtrl, Command::kQuit},
      {app_menu_id::kSettings, kVkOemComma, phi_framework::kShellKeyCtrl,
       Command::kOpenSettings},
      {app_menu_id::kBack, kVkLeft, phi_framework::kShellKeyAlt,
       Command::kBack},
      {app_menu_id::kForward, kVkRight, phi_framework::kShellKeyAlt,
       Command::kForward},
      // Mac's menu rows reach the key's dispatcher (CommandDispatcher.swift:
      // 85-91).
      {app_menu_id::kShowHistory, 'H', phi_framework::kShellKeyCtrl,
       Command::kShowHistory},
      {app_menu_id::kToggleSidebar, 'S', phi_framework::kShellKeyCtrl,
       Command::kToggleSidebar},
  };
  for (const auto& row : rows) {
    AppMenuAction action;
    ASSERT_TRUE(ResolveAppMenuItem(row.id, &action)) << row.id;
    EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind) << row.id;
    EXPECT_EQ(row.command, action.command) << row.id;
    KeyCommand key;
    ASSERT_TRUE(MapChord(row.vk, row.mods, &key)) << row.id;
    EXPECT_EQ(row.command, key.command) << row.id;
    // The shortcut text is the chord of the table, not a copy of it.
    BuildAndExpectLabel(row.id, ChordLabel(row.vk, row.mods));
  }
}

// Mac AppController+Menu.swift:681-694: right after Show Full History, with no
// shortcut; a window with no tab takes it too (:3744-3747 asks no page).
TEST(AppMenuTest, TheViewArchiveRowRunsItsClientCommandAndHasNoShortcut) {
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kViewArchive, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kViewArchive, action.command);
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, true, 0, 0);
  const MenuItem* item = FindById(menu.items, app_menu_id::kViewArchive);
  ASSERT_NE(nullptr, item);
  EXPECT_EQ("View Archive", item->label);
  EXPECT_TRUE(item->shortcut.empty());
  EXPECT_TRUE(item->enabled);
}

// About Phi has no shortcut (Mac's About has none, AppController+Menu.swift:
// 3542, Windows' neither); the row alone runs the client command.
TEST(AppMenuTest, TheAboutRowRunsItsClientCommandAndHasNoShortcut) {
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kAbout, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kOpenAbout, action.command);
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* item = FindById(menu.items, app_menu_id::kAbout);
  ASSERT_NE(nullptr, item);
  EXPECT_EQ("About Phi", item->label);
  EXPECT_TRUE(item->shortcut.empty());
}

// The Downloads row opens the downloads page and has no shortcut text;
// Ctrl+J stays the popup's key.
TEST(AppMenuTest, TheDownloadsRowHasNoShortcut) {
  BuildAndExpectLabel(app_menu_id::kDownloads, "");
  KeyCommand key;
  ASSERT_TRUE(MapChord('J', phi_framework::kShellKeyCtrl, &key));
  EXPECT_EQ(Command::kDownloads, key.command);
}

TEST(AppMenuTest, ChromiumRowsDispatchTheirCommandIds) {
  const struct {
    const char* id;
    int idc;
  } rows[] = {
      {app_menu_id::kPrint, kPrint},
      {app_menu_id::kFind, kFind},
      {app_menu_id::kZoomIn, kZoomPlus},
      {app_menu_id::kZoomOut, kZoomMinus},
      {app_menu_id::kZoomReset, kZoomNormal},
      {app_menu_id::kSavePage, kSavePage},
      {app_menu_id::kTaskManager, kTaskManager},
      {app_menu_id::kViewSource, kViewSource},
      {app_menu_id::kDevTools, kDevTools},
  };
  for (const auto& row : rows) {
    AppMenuAction action;
    ASSERT_TRUE(ResolveAppMenuItem(row.id, &action)) << row.id;
    EXPECT_EQ(AppMenuAction::Kind::kChromium, action.kind) << row.id;
    EXPECT_EQ(row.idc, action.idc) << row.id;
  }
}

// Both rows that show the downloads run the one client command (Mac's
// IDC_SHOW_DOWNLOADS, AppController+Menu.swift:2454-2455); the "..." row
// keeps its text and is on only while the framework's command is.
TEST(AppMenuTest, TheDownloadsRowsRunTheClientsShowDownloads) {
  for (const char* id : {app_menu_id::kDownloads, app_menu_id::kDownloadList}) {
    AppMenuAction action;
    ASSERT_TRUE(ResolveAppMenuItem(id, &action)) << id;
    EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind) << id;
    EXPECT_EQ(Command::kShowDownloads, action.command) << id;
  }
  FakeCommandHost host;
  MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  const MenuItem* row = FindById(menu.items, app_menu_id::kDownloads);
  ASSERT_NE(nullptr, row);
  EXPECT_EQ("Downloads", row->label);
  EXPECT_TRUE(row->enabled);
  menu = BuildAppMenu(host, 100, true, 0, 0);  // Placeholder mode: on.
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kDownloads)->enabled);
  menu = BuildAppMenu(host, 0, false, 0, 0);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kDownloads)->enabled);
  host.disabled_commands = {40012};
  menu = BuildAppMenu(host, 100, false, 0, 0);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kDownloads)->enabled);
}

TEST(AppMenuTest, UnknownIdsAndSeparatorsResolveToNothing) {
  AppMenuAction action;
  EXPECT_FALSE(ResolveAppMenuItem("", &action));
  EXPECT_FALSE(ResolveAppMenuItem("nope", &action));
  EXPECT_FALSE(ResolveAppMenuItem("app_history", &action));  // a submenu
  EXPECT_FALSE(ResolveAppMenuItem("downloads", &action));
  EXPECT_FALSE(ResolveAppMenuItem("settings", &action));
}

// Enabled state comes from IsChromiumCommandEnabled for the Chromium rows.
TEST(AppMenuTest, ChromiumRowsAreEnabledByTheFramework) {
  FakeCommandHost host;
  host.disabled_commands = {kPrint, kViewSource};
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kPrint)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kViewSource)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kFind)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kDevTools)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kNewTab)->enabled);
  // The query names the window.
  bool asked = false;
  for (const std::string& call : host.calls) {
    asked = asked || call == "enabled 100 35003";
  }
  EXPECT_TRUE(asked);
}

// Back, Forward and Reopen Closed Tab are client commands, but the framework
// still knows whether they can run (IDC_BACK 33000, IDC_FORWARD 33001,
// IDC_RESTORE_TAB 34028).
TEST(AppMenuTest, ClientRowsThatChromiumKnowsAboutFollowTheFramework) {
  FakeCommandHost host;
  host.disabled_commands = {33000, 33001, 34028, kShowHistory};
  const MenuSpec menu = BuildAppMenu(host, 100, false, 0, 0);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kShowHistory)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kBack)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kForward)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kReopenClosedTab)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kNewTab)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kBookmarkTab)->enabled);
}

// Mac's placeholder mode (an empty Phi window) disables the page commands
// (AppController+Menu.swift:3559-3587); the rest stays.
TEST(AppMenuTest, PlaceholderModeDisablesThePageCommands) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 100, true, 0, 0);
  for (const char* id :
       {app_menu_id::kBookmarkTab, app_menu_id::kPrint, app_menu_id::kFind,
        app_menu_id::kZoomIn, app_menu_id::kZoomOut, app_menu_id::kZoomReset,
        app_menu_id::kSavePage, app_menu_id::kViewSource,
        app_menu_id::kDevTools, app_menu_id::kBack, app_menu_id::kForward}) {
    EXPECT_FALSE(FindById(menu.items, id)->enabled) << id;
  }
  for (const char* id :
       {app_menu_id::kNewTab, app_menu_id::kNewWindow, app_menu_id::kQuit,
        app_menu_id::kSettings, app_menu_id::kAbout, app_menu_id::kTaskManager,
        app_menu_id::kShowHistory}) {
    EXPECT_TRUE(FindById(menu.items, id)->enabled) << id;
  }
}

// Without an instance (window id 0) nothing can be asked of a page.
TEST(AppMenuTest, NoInstanceDisablesThePageCommandsAndAsksNothing) {
  FakeCommandHost host;
  const MenuSpec menu = BuildAppMenu(host, 0, false, 0, 0);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kPrint)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kBookmarkTab)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kQuit)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kSettings)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kAbout)->enabled);
  EXPECT_TRUE(FindById(menu.items, app_menu_id::kNewTab)->enabled);
  // A Chromium command has no instance to run on.
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kTaskManager)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kShowHistory)->enabled);
  EXPECT_FALSE(FindById(menu.items, app_menu_id::kDownloads)->enabled);
  EXPECT_TRUE(host.calls.empty());
}

// --- Split with New Tab ---------------------------------------------------

// Right after New Tab (Windows phi_app_menu.cc:223-225). Usable only when the
// host says the current tab can take a new pane (Mac
// canSplitFocusedTabWithNewTab, BrowserState+Split.swift:1833-1838).
TEST(AppMenuTest, SplitWithNewTabFollowsTheHostsAnswer) {
  FakeCommandHost host;
  const auto enabled = [&](int64_t window, bool placeholder, bool can) {
    const MenuSpec menu =
        BuildAppMenu(host, window, placeholder, 0, 0, {}, {}, {}, {}, {}, can);
    EXPECT_EQ("Split with New Tab", menu.items.at(1).label);
    return menu.items.at(1).enabled;
  };
  EXPECT_TRUE(enabled(100, false, true));
  EXPECT_FALSE(enabled(100, false, false));
  EXPECT_FALSE(enabled(100, true, true));
  EXPECT_FALSE(enabled(0, false, true));
}

// --- The Spaces submenu ---------------------------------------------------

SpaceInfo Space(const std::string& id,
                const std::string& name,
                const std::string& profile = "Default") {
  SpaceInfo space;
  space.id = id;
  space.name = name;
  space.icon = "phi:phi-icon-" + id;
  space.profile_id = profile;
  space.profile_name = "Name of " + profile;
  return space;
}

ProfileInfo Profile(const std::string& id, const std::string& name) {
  ProfileInfo profile;
  profile.id = id;
  profile.name = name;
  return profile;
}

SpacesMenuState State(int count, const std::string& current = "s1") {
  SpacesMenuState state;
  for (int i = 1; i <= count; ++i) {
    state.spaces.push_back(
        Space("s" + std::to_string(i), "S" + std::to_string(i)));
  }
  state.current = current;
  state.profiles = {Profile("Default", "Person 1")};
  return state;
}

MenuSpec WithSpaces(const SpacesMenuState& state) {
  FakeCommandHost host;
  return BuildAppMenu(host, 100, false, 0, 0, {}, {}, state);
}

std::vector<MenuItem> SubmenuRows(const SpacesMenuState& state) {
  const MenuSpec menu = WithSpaces(state);
  const MenuItem* spaces = FindByLabel(menu.items, "Spaces");
  return spaces ? spaces->submenu : std::vector<MenuItem>();
}

// Windows phi_app_menu.cc:238: the first of the submenus, before History.
// Like the other submenu rows it has no icon.
TEST(AppMenuSpacesTest, SpacesIsTheFirstSubmenuOfTheRoot) {
  const MenuSpec menu = WithSpaces(State(1));
  const std::vector<std::string> labels = Labels(menu.items);
  ASSERT_GE(labels.size(), 10u);
  // After New Tab, Split with New Tab, New Window, New Incognito
  // Window and New Incognito Space;
  // Search Tabs\u2026 ends the first group.
  // Mac: Search Tabs with U+2026.
  EXPECT_EQ(
      (std::vector<std::string>{"Reopen Closed Tab", "Search Tabs\xE2\x80\xA6",
                                "-", "Spaces", "History"}),
      std::vector<std::string>(labels.begin() + 5, labels.begin() + 10));
  const MenuItem* spaces = FindByLabel(menu.items, "Spaces");
  EXPECT_EQ("app_spaces", spaces->id);
  EXPECT_EQ("", spaces->icon);
  EXPECT_TRUE(spaces->enabled);
}

TEST(AppMenuSpacesTest, WithoutSpacesThereIsNoSubmenu) {
  const MenuSpec menu = WithSpaces(SpacesMenuState());
  EXPECT_EQ(nullptr, FindByLabel(menu.items, "Spaces"));
}

// Mac AppController+Menu.swift:2504-2690: URL Rules after the Space rows,
// before the profile group (:2652-2666); Change
// Profile after Edit Theme (:2555-2563); Change Icon only
// with more than one Space (:2508);
// with one Space Next, Previous (:3899-3900) and Delete (canDeleteSpace,
// SpaceManager.swift:1249-1254) are disabled.
TEST(AppMenuSpacesTest, OneSpace) {
  const std::vector<MenuItem> rows = SubmenuRows(State(1));
  EXPECT_EQ((std::vector<std::string>{
                "New Space\xE2\x80\xA6", "Rename Space\xE2\x80\xA6",
                "Edit Theme\xE2\x80\xA6", "Change Profile",
                "Delete Space\xE2\x80\xA6", "-", "Next Space", "Previous Space",
                "-", "S1", "-", "URL Rules\xE2\x80\xA6", "-",
                "New Profile\xE2\x80\xA6", "Delete Profile"}),
            Labels(rows));
  EXPECT_TRUE(FindByLabel(rows, "Rename Space\xE2\x80\xA6")->enabled);
  // Mac's row has no condition (:2656-2662).
  EXPECT_EQ("app_url_rules", FindByLabel(rows, "URL Rules\xE2\x80\xA6")->id);
  EXPECT_TRUE(FindByLabel(rows, "URL Rules\xE2\x80\xA6")->enabled);
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kUrlRules, &action));
  EXPECT_EQ(Command::kOpenUrlRules, action.command);
  EXPECT_FALSE(FindByLabel(rows, "Delete Space\xE2\x80\xA6")->enabled);
  EXPECT_FALSE(FindByLabel(rows, "Next Space")->enabled);
  EXPECT_FALSE(FindByLabel(rows, "Previous Space")->enabled);
}

// The same Change Profile as the sidebar menu's (menu_specs.h
// ChangeProfileItem; Mac :2555-2563 and makeSpacesProfileSubmenu, :2672-2688):
// the shown Space's profile ticked, every row usable for it.
TEST(AppMenuSpacesTest, ChangeProfileListsTheProfilesForTheShownSpace) {
  SpacesMenuState state = State(2, "s2");
  state.spaces[1].profile_id = "Work";
  state.profiles = {Profile("Default", "Person 1"), Profile("Work", "Work")};
  const std::vector<MenuItem> rows = SubmenuRows(state);
  const MenuItem* entry = FindByLabel(rows, "Change Profile");
  ASSERT_NE(nullptr, entry);
  ASSERT_EQ(2u, entry->submenu.size());
  EXPECT_EQ("change_profile:Default", entry->submenu[0].id);
  EXPECT_FALSE(entry->submenu[0].checked);
  EXPECT_EQ("change_profile:Work", entry->submenu[1].id);
  EXPECT_TRUE(entry->submenu[1].checked);
  EXPECT_TRUE(entry->submenu[0].enabled);
  EXPECT_TRUE(entry->submenu[1].enabled);
}

// The default Space's rows are disabled (Mac :3888-3892).
TEST(AppMenuSpacesTest, TheDefaultSpacesChangeProfileRowsAreDisabled) {
  SpacesMenuState state = State(1);
  state.spaces[0].id = "default-space";
  state.current = "default-space";
  const std::vector<MenuItem> rows = SubmenuRows(state);
  const MenuItem* entry = FindByLabel(rows, "Change Profile");
  ASSERT_NE(nullptr, entry);
  ASSERT_EQ(1u, entry->submenu.size());
  EXPECT_FALSE(entry->submenu[0].enabled);
  EXPECT_TRUE(entry->submenu[0].checked);
}

TEST(AppMenuSpacesTest, SeveralSpaces) {
  const std::vector<MenuItem> rows = SubmenuRows(State(3, "s2"));
  EXPECT_EQ(
      (std::vector<std::string>{
          "New Space\xE2\x80\xA6", "Rename Space\xE2\x80\xA6",
          "Change Icon\xE2\x80\xA6", "Edit Theme\xE2\x80\xA6", "Change Profile",
          "Delete Space\xE2\x80\xA6", "-", "Next Space", "Previous Space", "-",
          "S1", "S2", "S3", "-", "URL Rules\xE2\x80\xA6", "-",
          "New Profile\xE2\x80\xA6", "Delete Profile"}),
      Labels(rows));
  EXPECT_TRUE(FindByLabel(rows, "Delete Space\xE2\x80\xA6")->enabled);
  EXPECT_TRUE(FindByLabel(rows, "Next Space")->enabled);
  EXPECT_TRUE(FindByLabel(rows, "Previous Space")->enabled);
  // The default chords of shortcut_table.cc.
  EXPECT_EQ("Ctrl+Alt+Right", FindByLabel(rows, "Next Space")->shortcut);
  EXPECT_EQ("Ctrl+Alt+Left", FindByLabel(rows, "Previous Space")->shortcut);
}

// The Space rows are the overflow menu's (one implementation), without the
// profile name (Mac's rows have none, AppController+Menu.swift:2604-2627).
TEST(AppMenuSpacesTest, TenSpaceRowsAreTheOverflowMenusWithoutTheProfile) {
  const SpacesMenuState state = State(10, "s3");
  const std::vector<MenuItem> rows = SubmenuRows(state);
  const MenuSpec overflow = BuildOverflowMenu(state.spaces, "s3", 0, 0);
  for (size_t i = 0; i < 10; ++i) {
    const std::string id = "space:s" + std::to_string(i + 1);
    const MenuItem* row = FindById(rows, id);
    ASSERT_NE(nullptr, row) << id;
    EXPECT_EQ(overflow.items[i].label, row->label);
    EXPECT_EQ(overflow.items[i].icon, row->icon);
    EXPECT_EQ(overflow.items[i].shortcut, row->shortcut);
    EXPECT_EQ(overflow.items[i].checked, row->checked);
    EXPECT_EQ("", row->detail);
  }
  EXPECT_EQ("phi:phi-icon-s1", FindById(rows, "space:s1")->icon);
  EXPECT_TRUE(FindById(rows, "space:s3")->checked);
  EXPECT_FALSE(FindById(rows, "space:s1")->checked);
  EXPECT_EQ("Ctrl+9", FindById(rows, "space:s9")->shortcut);
  EXPECT_EQ("", FindById(rows, "space:s10")->shortcut);
}

TEST(AppMenuSpacesTest, TheSpaceRowsCarryTheSidebarMenusIds) {
  const std::vector<MenuItem> rows = SubmenuRows(State(2));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kNewSpace));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kRenameSpace));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kChangeIcon));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kEditTheme));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kDeleteSpace));
  EXPECT_NE(nullptr, FindById(rows, menu_id::kNewProfile));
}

TEST(AppMenuSpacesTest, NextAndPreviousRunTheKeysCommands) {
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kNextSpace, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kNextSpace, action.command);
  ASSERT_TRUE(ResolveAppMenuItem(app_menu_id::kPreviousSpace, &action));
  EXPECT_EQ(Command::kPreviousSpace, action.command);
}

// Mac rebuildDeleteProfileSubmenu (AppController+Menu.swift:1108-1142) and
// :3832-3844 (a profile in use is disabled).
TEST(AppMenuSpacesTest, WithOnlyTheDefaultProfileThereIsNothingToDelete) {
  const std::vector<MenuItem> rows = SubmenuRows(State(1));
  const MenuItem* parent = FindByLabel(rows, "Delete Profile");
  ASSERT_NE(nullptr, parent);
  EXPECT_TRUE(parent->enabled);
  EXPECT_EQ((std::vector<std::string>{"No Profiles to Delete"}),
            Labels(parent->submenu));
  EXPECT_FALSE(parent->submenu[0].enabled);
}

TEST(AppMenuSpacesTest, AnUnusedProfileIsOfferedAndOneInUseIsNot) {
  SpacesMenuState state = State(1);
  state.spaces.push_back(Space("s2", "S2", "Profile 2"));
  state.profiles.push_back(Profile("Profile 1", "Spare"));
  state.profiles.push_back(Profile("Profile 2", "Work"));
  const std::vector<MenuItem> rows = SubmenuRows(state);
  const std::vector<MenuItem>& offered =
      FindByLabel(rows, "Delete Profile")->submenu;
  // The default profile is never listed; the framework's order.
  EXPECT_EQ((std::vector<std::string>{"Spare",
                                      "Work \xE2\x80\x94 in use by a Space"}),
            Labels(offered));
  EXPECT_TRUE(offered[0].enabled);
  EXPECT_FALSE(offered[1].enabled);
  EXPECT_EQ("app_delete_profile:Profile 1", offered[0].id);
}

TEST(AppMenuSpacesTest, DeleteProfileIdsRoundTripAndOnlyTheirOwnFormIsRead) {
  std::string id;
  EXPECT_TRUE(ParseDeleteProfileItemId(DeleteProfileItemId("Profile 1"), &id));
  EXPECT_EQ("Profile 1", id);
  for (const char* other : {"", "app_delete_profile:", "app_delete_profiles",
                            "profile:Profile 1", "space:s1"}) {
    EXPECT_FALSE(ParseDeleteProfileItemId(other, &id)) << other;
  }
}

TEST(AppMenuSpacesTest, IdsStayUniqueAndNonEmpty) {
  SpacesMenuState state = State(3);
  state.profiles.push_back(Profile("Profile 1", "Spare"));
  std::vector<std::string> ids;
  CollectIds(WithSpaces(state).items, &ids);
  EXPECT_EQ(ids.size(), std::set<std::string>(ids.begin(), ids.end()).size());
  for (const std::string& id : ids) {
    EXPECT_FALSE(id.empty());
  }
}

// The profile button's menu is Mac's
// (populateProfileMenu, AppController+Menu.swift:2435-2455) without Manage
// Bookmarks (no bookmark manager page on Linux); Sign in only for a guest
// (below); the shortcut texts are the "..." menu's for the same command.
TEST(AppMenuTest, TheProfileButtonMenuIsMacsRowsWithTheirShortcuts) {
  FakeCommandHost host;
  const MenuSpec menu = BuildProfileButtonMenu(host, 100, 8, 655, false);
  EXPECT_EQ(8, menu.x);
  EXPECT_EQ(655, menu.y);
  EXPECT_EQ((std::vector<std::string>{"Download List", "Manage Extensions", "-",
                                      "New Tab", "New Incognito Space",
                                      "New Incognito Window", "-", "Settings"}),
            Labels(menu.items));
  std::vector<std::string> shortcuts;
  for (const MenuItem& item : menu.items) {
    if (!item.separator) {
      shortcuts.push_back(item.shortcut);
      EXPECT_TRUE(item.enabled) << item.label;
      EXPECT_TRUE(item.submenu.empty()) << item.label;
    }
  }
  EXPECT_EQ((std::vector<std::string>{"", "", "Ctrl+T", "Ctrl+Alt+N",
                                      "Ctrl+Shift+N", "Ctrl+,"}),
            shortcuts);
}

// Each row is a command that exists: Download List is the client's Show
// Downloads (as the popup's footer, downloads_ui.cc).
TEST(AppMenuTest, TheProfileButtonMenuRowsRunTheExistingCommands) {
  FakeCommandHost host;
  const MenuSpec menu = BuildProfileButtonMenu(host, 100, 0, 0, false);
  ASSERT_EQ(8U, menu.items.size());
  AppMenuAction action;
  ASSERT_TRUE(ResolveAppMenuItem(menu.items[0].id, &action));
  EXPECT_EQ(AppMenuAction::Kind::kClient, action.kind);
  EXPECT_EQ(Command::kShowDownloads, action.command);
  EXPECT_EQ(app_menu_id::kManageExtensions, menu.items[1].id);
  EXPECT_EQ(app_menu_id::kNewTab, menu.items[3].id);
  EXPECT_EQ(app_menu_id::kNewIncognitoSpace, menu.items[4].id);
  EXPECT_EQ(app_menu_id::kNewIncognitoWindow, menu.items[5].id);
  EXPECT_EQ(app_menu_id::kSettings, menu.items[7].id);
}

// As the "..." menu's rows: Chromium's command asks the framework, the
// extensions page needs an instance, the client's commands do not.
TEST(AppMenuTest, TheProfileButtonMenuRowsFollowTheInstanceAndTheFramework) {
  FakeCommandHost host;
  host.disabled_commands.insert(40012);
  MenuSpec menu = BuildProfileButtonMenu(host, 100, 0, 0, false);
  ASSERT_EQ(8U, menu.items.size());
  EXPECT_FALSE(menu.items[0].enabled);
  EXPECT_TRUE(menu.items[1].enabled);

  host.disabled_commands.clear();
  menu = BuildProfileButtonMenu(host, 0, 0, 0, false);
  EXPECT_FALSE(menu.items[0].enabled);
  EXPECT_FALSE(menu.items[1].enabled);
  EXPECT_TRUE(menu.items[3].enabled);
  EXPECT_TRUE(menu.items[4].enabled);
  EXPECT_TRUE(menu.items[5].enabled);
  EXPECT_TRUE(menu.items[7].enabled);
}

// A user who is not signed in gets "Sign in"
// as the last row, right after Settings with no divider between (Mac
// AppController+Menu.swift:2472-2475, the condition !isAuthenticated); no
// shortcut, always on (:4002-4004).
TEST(AppMenuTest, TheProfileButtonMenuEndsWithSignInForAGuest) {
  FakeCommandHost host;
  const MenuSpec menu = BuildProfileButtonMenu(host, 100, 0, 0, true);
  EXPECT_EQ((std::vector<std::string>{"Download List", "Manage Extensions", "-",
                                      "New Tab", "New Incognito Space",
                                      "New Incognito Window", "-", "Settings",
                                      "Sign in"}),
            Labels(menu.items));
  const MenuItem& last = menu.items.back();
  EXPECT_EQ(app_menu_id::kSignIn, last.id);
  EXPECT_TRUE(last.enabled);
  EXPECT_EQ("", last.shortcut);
  // Not a command of the "..." menu's table: the menu UI decodes it.
  AppMenuAction action;
  EXPECT_FALSE(ResolveAppMenuItem(last.id, &action));
}

// "Sign in" is offered only by a build that can sign in, and then only to a
// user who is not signed in (Mac AppController+Menu.swift:2470, :4007:
// PhiBuildCapabilities.supportsAuthentication && !isAuthenticated). An
// open-source build has no sign-in, so its guest never gets the row.
TEST(AppMenuTest, OnlyABuildThatCanSignInOffersSignInToAGuest) {
  EXPECT_TRUE(ProfileMenuOffersSignIn(/*supports_authentication=*/true,
                                      /*signed_in=*/false));
  EXPECT_FALSE(ProfileMenuOffersSignIn(/*supports_authentication=*/true,
                                       /*signed_in=*/true));
  EXPECT_FALSE(ProfileMenuOffersSignIn(/*supports_authentication=*/false,
                                       /*signed_in=*/false));
  EXPECT_FALSE(ProfileMenuOffersSignIn(/*supports_authentication=*/false,
                                       /*signed_in=*/true));
}

}  // namespace
}  // namespace phi_client
