// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/app_menu.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "client/agent_autoview.h"
#include "client/command_host.h"
#include "client/extension_list.h"
#include "client/i18n.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/recent_history.h"
#include "client/space_model.h"

namespace phi_client {

namespace {

// chrome/app/chrome_command_ids.h; that header is not included.
constexpr int kIdcBack = 33000;
constexpr int kIdcForward = 33001;
constexpr int kIdcRestoreTab = 34028;
constexpr int kIdcPrint = 35003;
constexpr int kIdcSavePage = 35004;
constexpr int kIdcFind = 37000;
constexpr int kIdcZoomPlus = 38001;
constexpr int kIdcZoomNormal = 38002;
constexpr int kIdcZoomMinus = 38003;
constexpr int kIdcTaskManager = 40006;
constexpr int kIdcShowHistory = 40010;

// The shortcut labels of the client commands are the chords of
// key_commands.cc; Chromium's rows show Chromium's own accelerators
// (accelerator_table.cc).
enum class Needs {
  kNothing,  // always enabled
  kPage,     // an instance that shows a page (not placeholder mode)
  kWindow,   // an instance, also one with no tab
  kSplit,    // a page whose current tab can take a new pane (`can_split`)
  kNever,    // a heading: never enabled, no command
};

struct Row {
  const char* id;
  const char* label;
  const char* shortcut;
  const char* parent;  // the id of the submenu row it sits in, or nullptr
  bool separator;
  bool submenu;  // a row that only opens its children
  AppMenuAction action;
  Needs needs;
  // A client command the framework can also answer for: enabled only while
  // this Chromium command is (0: not asked).
  int enabled_idc;
  // `label` is an i18n key (client/i18n.h), looked up as the menu opens: a
  // constexpr table cannot call it.
  bool label_is_key = false;
};

constexpr AppMenuAction Client(Command command) {
  return {AppMenuAction::Kind::kClient, command, 0};
}
constexpr AppMenuAction Chromium(int idc) {
  return {AppMenuAction::Kind::kChromium, Command::kNewTab, idc};
}

// The label of Item() and Sub() is a catalog key (client/i18n.h).
constexpr Row Item(const char* id,
                   const char* label,
                   const char* shortcut,
                   const char* parent,
                   AppMenuAction action,
                   Needs needs,
                   int enabled_idc = 0) {
  return {id,    label,  shortcut, parent,      false,
          false, action, needs,    enabled_idc, true};
}
constexpr Row Sub(const char* id, const char* label) {
  return {id, label, "", nullptr, false, true, {}, Needs::kNothing, 0, true};
}
// KeyedSub and KeyedItem: the same as Sub and Item, kept for the rows that
// already used them (Mac's key and English, i18n/en/client.json).
constexpr Row KeyedSub(const char* id, const char* key) {
  return {id, key, "", nullptr, false, true, {}, Needs::kNothing, 0, true};
}
constexpr Row KeyedItem(const char* id,
                        const char* key,
                        const char* parent,
                        AppMenuAction action) {
  return {id, key, "", parent, false, false, action, Needs::kNothing, 0, true};
}
constexpr Row Sep(const char* parent) {
  return {"", "", "", parent, true, false, {}, Needs::kNothing, 0};
}

// The text a row shows: its label looked up in the catalog (a separator's
// empty label is kept as it is).
std::string RowText(const Row& row) {
  return row.label_is_key ? std::string(i18n::T(row.label)) : row.label;
}

// Children follow their submenu row's id in `parent`; the order is the order
// shown. The root's own order is the order of the rows with no parent.
const Row kRows[] = {
    Item(app_menu_id::kNewTab,
         "linux.appMenu.newTab",
         "Ctrl+T",
         nullptr,
         Client(Command::kNewTab),
         Needs::kNothing),
    // Mac's "Split with New Tab" (AppController+Menu.swift:1319-1320), with
    // Windows' chord.
    Item(app_menu_id::kSplitWithNewTab,
         "app.tabMenu.splitWithNewTab",
         "Ctrl+Shift+\\",
         nullptr,
         Client(Command::kSplitWithNewTab),
         Needs::kSplit),
    Item(app_menu_id::kNewWindow,
         "linux.appMenu.newWindow",
         "Ctrl+N",
         nullptr,
         Client(Command::kNewWindow),
         Needs::kNothing),
    // Windows' place, after New Window (phi_app_menu.cc:227-228); Mac's
    // File menu row "New Incognito Window", Cmd+Shift+N (Shortcuts.swift:
    // 625). No icon: no row of this menu has one. It runs what the key runs
    // (RunKey: not while the gate is shut).
    Item(app_menu_id::kNewIncognitoWindow,
         "linux.appMenu.newIncognitoWindow",
         "Ctrl+Shift+N",
         nullptr,
         Client(Command::kNewIncognitoWindow),
         Needs::kNothing),
    // Right under it, Windows' place (phi_app_menu.cc:229-231); Mac's File
    // menu row (AppController+Menu.swift:939-957). It runs what Ctrl+Alt+N
    // runs (RunKey: not while the gate is shut).
    Item(app_menu_id::kNewIncognitoSpace,
         "app.fileMenu.createNewIncognitoSpace",
         "Ctrl+Alt+N",
         nullptr,
         Client(Command::kNewIncognitoSpace),
         Needs::kNothing),
    Item(app_menu_id::kReopenClosedTab,
         "linux.appMenu.reopenClosedTab",
         "Ctrl+Shift+T",
         nullptr,
         Client(Command::kReopenClosedTab),
         Needs::kNothing,
         kIdcRestoreTab),
    // Tab search:
    // Mac's Tab menu row, last of the tab commands (main_menu_builder.mm:
    // 614-615, IDS_SEARCH_TABS "Search Tabs...", generated_resources.grd:
    // 1759-1760). It runs what Ctrl+Shift+A runs.
    Item(app_menu_id::kSearchTabs,
         "linux.appMenu.searchTabs",
         "Ctrl+Shift+A",
         nullptr,
         Client(Command::kTabSearch),
         Needs::kNothing),
    Sep(nullptr),
    // Windows' place: the first of the submenus (phi_app_menu.cc:238). Its
    // rows are made from what the window has (SpacesRows).
    KeyedSub(app_menu_id::kSpaces, "app.mainMenu.spaces"),
    Sub(app_menu_id::kHistory, "linux.appMenu.history"),
    Item(app_menu_id::kBookmarkTab,
         "app.bookmarksMenu.addOrEditCurrentTab",
         "Ctrl+D",
         nullptr,
         Client(Command::kBookmarkTab),
         Needs::kPage),
    // Windows' place, after Bookmarks (phi_app_menu.cc:241). Linux differs:
    // the row opens or switches to the downloads page, as the popup's footer
    // does (LinuxShellController::ShowDownloads), and shows no chord; Ctrl+J
    // and the footer's button open the popup. Windows' row opens the popup and
    // Mac has no such row. To undo: "Ctrl+J" and Client(Command::kDownloads)
    // here.
    Item(app_menu_id::kDownloads,
         "linux.appMenu.downloads",
         "",
         nullptr,
         Client(Command::kShowDownloads),
         Needs::kWindow,
         kIdcShowDownloads),
    // Windows' place, after Downloads (phi_app_menu.cc:242). No icon: no
    // row of this menu has one. Its rows are ExtensionRows().
    Sub(app_menu_id::kExtensions, "linux.appMenu.extensions"),
    Sep(nullptr),
    Sub(app_menu_id::kZoom, "linux.appMenu.zoom"),
    Item(app_menu_id::kPrint,
         "linux.appMenu.print",
         "Ctrl+P",
         nullptr,
         Chromium(kIdcPrint),
         Needs::kPage),
    Item(app_menu_id::kFind,
         "linux.appMenu.find",
         "Ctrl+F",
         nullptr,
         Chromium(kIdcFind),
         Needs::kPage),
    // Reader View: Mac's words and chord (AppController+
    // Menu.swift:468-471), Windows' place (phi_app_menu.cc:250-252). Mac
    // greys it only where there is no page (:3757-3760): an empty Phi window
    // here. It runs what Ctrl+Alt+R runs.
    Item(app_menu_id::kToggleReaderView,
         "app.viewMenu.toggleReaderView",
         "Ctrl+Alt+R",
         nullptr,
         Client(Command::kToggleReaderView),
         Needs::kPage),
    // Mac's View menu section "Layout Mode" (AppController+Menu.swift:
    // 508-531: Balanced, Performance, Comfortable; no key equivalents) as a
    // submenu, the shape Windows gives it (phi_app_menu.cc:261-262, :303-311).
    // Comfortable is not built. The tick follows the stored mode.
    KeyedSub(app_menu_id::kLayoutMode, "app.viewMenu.layoutModeSectionTitle"),
    KeyedItem(app_menu_id::kLayoutBalanced,
              "settings.general.layoutMode.balancedOption",
              app_menu_id::kLayoutMode,
              Client(Command::kSetLayoutBalanced)),
    KeyedItem(app_menu_id::kLayoutPerformance,
              "settings.general.layoutMode.performanceOption",
              app_menu_id::kLayoutMode,
              Client(Command::kSetLayoutPerformance)),
    // Mac's View row (AppController+Menu.swift:553-560, Cmd+S as
    // Ctrl+S), right after the layout rows as in Mac's View menu.
    // Mac does not grey it in an empty window (:3584-3611); greyed in
    // Performance (BuildLevel), as Windows greys it where it cannot act
    // (phi_app_menu.cc:500-501).
    Item(app_menu_id::kToggleSidebar,
         "app.viewMenu.toggleSidebar",
         "Ctrl+S",
         nullptr,
         Client(Command::kToggleSidebar),
         Needs::kNothing),
    Sub(app_menu_id::kMoreTools, "linux.appMenu.moreTools"),
    Sep(nullptr),
    // Mac's app menu Settings (Cmd+,, AppController+Menu.swift:2449-2450);
    // Windows' "..." menu, after the separator (phi_app_menu.cc:258).
    Item(app_menu_id::kSettings,
         "linux.appMenu.settings",
         "Ctrl+,",
         nullptr,
         Client(Command::kOpenSettings),
         Needs::kNothing),
    // Mac's app menu About (AppController+Menu.swift:3542, no shortcut);
    // Windows has it in a Help submenu (phi_app_menu.cc:330), which this
    // menu does not have.
    Item(app_menu_id::kAbout,
         "linux.appMenu.about",
         "",
         nullptr,
         Client(Command::kOpenAbout),
         Needs::kNothing),
    Item(app_menu_id::kQuit,
         "linux.appMenu.quit",
         "Ctrl+Q",
         nullptr,
         Client(Command::kQuit),
         Needs::kNothing),

    Item(app_menu_id::kZoomIn,
         "linux.appMenu.zoomIn",
         "Ctrl+=",
         app_menu_id::kZoom,
         Chromium(kIdcZoomPlus),
         Needs::kPage),
    Item(app_menu_id::kZoomOut,
         "linux.appMenu.zoomOut",
         "Ctrl+-",
         app_menu_id::kZoom,
         Chromium(kIdcZoomMinus),
         Needs::kPage),
    Item(app_menu_id::kZoomReset,
         "linux.appMenu.actualSize",
         "Ctrl+0",
         app_menu_id::kZoom,
         Chromium(kIdcZoomNormal),
         Needs::kPage),

    Item(app_menu_id::kBack,
         "linux.appMenu.back",
         "Alt+Left",
         app_menu_id::kHistory,
         Client(Command::kBack),
         Needs::kPage,
         kIdcBack),
    Item(app_menu_id::kForward,
         "linux.appMenu.forward",
         "Alt+Right",
         app_menu_id::kHistory,
         Client(Command::kForward),
         Needs::kPage,
         kIdcForward),
    Sep(app_menu_id::kHistory),
    // Mac IDS_HISTORY_CLOSED_MAC (generated_resources.grd:16496-16498).
    Item(app_menu_id::kHistoryClosedHeading,
         "linux.appMenu.recentlyClosed",
         "",
         app_menu_id::kHistory,
         {},
         Needs::kNever),
    Sep(app_menu_id::kHistory),
    // Mac IDS_HISTORY_VISITED_MAC (generated_resources.grd:16493-16495). Mac
    // keeps the heading when no page is listed, as for the closed section.
    Item(app_menu_id::kHistoryVisitedHeading,
         "linux.appMenu.recentlyVisited",
         "",
         app_menu_id::kHistory,
         {},
         Needs::kNever),
    Sep(app_menu_id::kHistory),
    Item(app_menu_id::kShowHistory,
         "linux.appMenu.showFullHistory",
         "Ctrl+H",
         app_menu_id::kHistory,
         Client(Command::kShowHistory),
         Needs::kWindow,
         kIdcShowHistory),
    // Mac AppController+Menu.swift:681-694: right after Show Full History,
    // no key. Off the record it is dropped with that row.
    Item(app_menu_id::kViewArchive,
         "app.historyMenu.viewArchive",
         "",
         app_menu_id::kHistory,
         Client(Command::kViewArchive),
         Needs::kWindow),

    // No chord; Ctrl+S is Toggle Sidebar.
    Item(app_menu_id::kSavePage,
         "linux.appMenu.savePageAs",
         "",
         app_menu_id::kMoreTools,
         Chromium(kIdcSavePage),
         Needs::kPage),
    Item(app_menu_id::kTaskManager,
         "linux.appMenu.taskManager",
         "Shift+Esc",
         app_menu_id::kMoreTools,
         Chromium(kIdcTaskManager),
         Needs::kNothing),
    Item(app_menu_id::kViewSource,
         "linux.appMenu.viewSource",
         "Ctrl+U",
         app_menu_id::kMoreTools,
         Chromium(kIdcViewSource),
         Needs::kPage),
    Item(app_menu_id::kDevTools,
         "linux.appMenu.developerTools",
         "Ctrl+Shift+I",
         app_menu_id::kMoreTools,
         Chromium(kIdcDevTools),
         Needs::kPage),
    // Agent Autoview; Windows' place in its Tools submenu
    // (phi_app_menu.cc:333).
    // Not a command of this table: AppMenuUi decodes it as a toggle, and
    // BuildLevel gives it its tick and grey from the host's answer.
    Item(app_menu_id::kAgentAutoview,
         "app.viewMenu.agentAutoview",
         "",
         app_menu_id::kMoreTools,
         {},
         Needs::kNever),
};

bool SameParent(const char* a, const char* b) {
  if (!a || !b) {
    return a == b;
  }
  return std::string(a) == b;
}

// The recently closed tabs as rows (Mac HistoryMenuBridge::AddItemToMenu,
// history_menu_bridge.mm:297-334): the title, the URL when there is none,
// shortened in the middle; the page's favicon; the tooltip "<title>\n<url>".
std::vector<MenuItem> ClosedRows(int64_t window_id,
                                 const std::vector<ClosedTab>& closed) {
  std::vector<MenuItem> rows;
  for (const ClosedTab& tab : closed) {
    MenuItem row;
    row.id = ClosedTabItemId(tab.session_id);
    row.label = ElideMiddle(tab.title.empty() ? tab.url : tab.title);
    row.page_url = tab.url;
    row.tooltip = tab.title + "\n" + tab.url;
    row.enabled = window_id != 0;
    rows.push_back(std::move(row));
  }
  return rows;
}

// The visited pages as rows (history_menu_bridge.mm:608-626), built as the
// closed rows are.
std::vector<MenuItem> VisitedRows(int64_t window_id,
                                  const std::vector<VisitedPage>& visited) {
  std::vector<MenuItem> rows;
  for (const VisitedPage& page : visited) {
    MenuItem row;
    row.id = VisitedItemId(rows.size());
    row.label = ElideMiddle(page.title.empty() ? page.url : page.title);
    row.page_url = page.url;
    row.tooltip = page.title + "\n" + page.url;
    row.enabled = window_id != 0;
    rows.push_back(std::move(row));
  }
  return rows;
}

MenuItem CommandRow(const char* id,
                    std::string_view label,
                    bool enabled = true,
                    const char* shortcut = "") {
  MenuItem item;
  item.id = id;
  item.label = std::string(label);
  item.enabled = enabled;
  item.shortcut = shortcut;
  return item;
}

MenuItem Divider() {
  MenuItem item;
  item.separator = true;
  return item;
}

// Every profile but the default one, one a Space uses greyed (Mac
// rebuildDeleteProfileSubmenu, AppController+Menu.swift:1108-1142, and its
// validation :3832-3844). The client refuses the deletion again whatever the
// menu offered.
std::vector<MenuItem> DeleteProfileRows(const SpacesMenuState& state) {
  std::vector<MenuItem> rows;
  for (const ProfileInfo& profile : state.profiles) {
    if (profile.IsDefault()) {
      continue;
    }
    const bool in_use = std::any_of(
        state.spaces.begin(), state.spaces.end(),
        [&](const SpaceInfo& space) { return space.profile_id == profile.id; });
    MenuItem row;
    row.id = DeleteProfileItemId(profile.id);
    row.label = in_use ? i18n::Tf("app.spacesMenu.deleteProfile.inUseLabel",
                                  {profile.name})
                       : profile.name;
    row.enabled = !in_use;
    rows.push_back(std::move(row));
  }
  if (rows.empty()) {
    rows.push_back(CommandRow(
        app_menu_id::kNoProfiles,
        i18n::T("app.spacesMenu.deleteProfile.emptyPlaceholder"), false));
  }
  return rows;
}

// Mac's Spaces menu (rebuildSpacesMenu, AppController+Menu.swift:2504-2690);
// Change Profile is the sidebar menu's
// (ChangeProfileItem). Next, Previous and
// Delete need a second Space (:3899-3900; canDeleteSpace,
// SpaceManager.swift:1249-1254); Change Icon is not there with one (:2508).
std::vector<MenuItem> SpacesRows(const SpacesMenuState& state) {
  const bool several = state.spaces.size() > 1;
  std::vector<MenuItem> rows;
  rows.push_back(
      CommandRow(menu_id::kNewSpace,
                 i18n::T("app.activeSpaceContextMenu.newSpaceAction")));
  rows.push_back(
      CommandRow(menu_id::kRenameSpace,
                 i18n::T("app.activeSpaceContextMenu.renameSpaceAction")));
  if (several) {
    rows.push_back(
        CommandRow(menu_id::kChangeIcon, i18n::T("app.spacesMenu.changeIcon")));
  }
  rows.push_back(
      CommandRow(menu_id::kEditTheme, i18n::T("app.spacesMenu.changeTheme")));
  // After Edit Theme, before Delete Space (:2555-2563).
  const auto shown = std::find_if(
      state.spaces.begin(), state.spaces.end(),
      [&](const SpaceInfo& space) { return space.id == state.current; });
  const bool listed = shown != state.spaces.end();
  rows.push_back(ChangeProfileItem(state.profiles,
                                   listed ? shown->profile_id : std::string(),
                                   listed && shown->id != kDefaultSpaceId &&
                                       !IsIncognitoSpaceId(shown->id)));
  rows.push_back(CommandRow(
      menu_id::kDeleteSpace,
      i18n::T("app.activeSpaceContextMenu.deleteSpaceAction"),
      StoredSpaceCount(state.spaces) > 1 || IsAgentSpaceId(state.current)));
  rows.push_back(Divider());
  // The chords of key_commands.cc.
  rows.push_back(CommandRow(app_menu_id::kNextSpace,
                            i18n::T("app.spacesMenu.nextSpace"), several,
                            "Ctrl+Alt+Right"));
  rows.push_back(CommandRow(app_menu_id::kPreviousSpace,
                            i18n::T("app.spacesMenu.previousSpace"), several,
                            "Ctrl+Alt+Left"));
  rows.push_back(Divider());
  // The overflow menu's rows; Mac's here carry no profile name (:2604-2627).
  for (MenuItem& row : SpaceRows(state.spaces, state.current)) {
    row.detail.clear();
    rows.push_back(std::move(row));
  }
  rows.push_back(Divider());
  // URL Rules between the Space rows and the profile group (:2652-2666):
  // the settings window's editor.
  rows.push_back(
      CommandRow(app_menu_id::kUrlRules, i18n::T("app.spacesMenu.urlRules")));
  rows.push_back(Divider());
  rows.push_back(
      CommandRow(menu_id::kNewProfile, i18n::T("app.spacesMenu.newProfile")));
  MenuItem remove =
      CommandRow(app_menu_id::kDeleteProfiles,
                 i18n::T("app.spacesMenu.deleteProfile.submenuTitle"));
  remove.submenu = DeleteProfileRows(state);
  rows.push_back(std::move(remove));
  return rows;
}

// An extension's row id is this and the extension's id.
constexpr char kExtensionPrefix[] = "app_extension:";

// The Extensions submenu (Windows phi_app_menu.cc:762-803).
std::vector<MenuItem> ExtensionRows(
    int64_t window_id,
    const std::vector<ExtensionItem>& extensions) {
  std::vector<MenuItem> rows = {
      CommandRow(app_menu_id::kManageExtensions,
                 i18n::T("linux.appMenu.manageExtensions"), window_id != 0)};
  for (const ExtensionItem& extension : extensions) {
    if (!extension.visible) {
      continue;
    }
    if (rows.size() == 1) {
      rows.push_back(Divider());
    }
    MenuItem row;
    row.id = kExtensionPrefix + extension.id;
    row.label = extension.name.empty() ? extension.id : extension.name;
    row.enabled = extension.enabled && window_id != 0;
    rows.push_back(std::move(row));
  }
  return rows;
}

// What the rows made at opening are filled with.
struct MenuData {
  const std::vector<ClosedTab>& closed;
  const std::vector<VisitedPage>& visited;
  const SpacesMenuState& spaces;
  const std::vector<ExtensionItem>& extensions;
  const AutoviewMenuState& autoview;
  bool can_split;
  bool reader_on;
  int64_t peek;
  LayoutMode layout_mode;
};

// The closed rows go right after the "Recently Closed" heading and the
// visited rows after "Recently Visited" (Mac history_menu_bridge.mm:156-203).
std::vector<MenuItem> BuildLevel(CommandHost& host,
                                 int64_t window_id,
                                 bool placeholder,
                                 const char* parent,
                                 const MenuData& data) {
  std::vector<MenuItem> items;
  for (const Row& row : kRows) {
    if (!SameParent(row.parent, parent)) {
      continue;
    }
    MenuItem item;
    if (row.separator) {
      item.separator = true;
      items.push_back(std::move(item));
      continue;
    }
    item.id = row.id;
    item.label = RowText(row);
    item.shortcut = row.shortcut;
    if (row.submenu) {
      if (std::string(row.id) == app_menu_id::kSpaces) {
        if (data.spaces.spaces.empty()) {
          continue;
        }
        item.submenu = SpacesRows(data.spaces);
      } else if (std::string(row.id) == app_menu_id::kExtensions) {
        item.submenu = ExtensionRows(window_id, data.extensions);
      } else {
        item.submenu = BuildLevel(host, window_id, placeholder, row.id, data);
      }
      items.push_back(std::move(item));
      continue;
    }
    const bool page_ok = window_id != 0 && !placeholder;
    item.enabled = row.needs == Needs::kNothing ||
                   (row.needs == Needs::kWindow && window_id != 0) ||
                   (row.needs == Needs::kPage && page_ok) ||
                   (row.needs == Needs::kSplit && page_ok && data.can_split);
    // A Chromium command runs on an instance, and the framework says whether
    // it is enabled there.
    if (row.action.kind == AppMenuAction::Kind::kChromium) {
      // Chromium's page commands are asked of the shown Peek, where they run
      // (LinuxShellController::PageCommandTarget).
      const int64_t answering =
          data.peek != 0 && (ActsOnReaderPage(row.action.idc) ||
                             row.action.idc == kIdcViewSource)
              ? data.peek
              : window_id;
      item.enabled = item.enabled && window_id != 0 &&
                     host.IsChromiumCommandEnabled(answering, row.action.idc);
    } else if (row.enabled_idc != 0 && item.enabled && window_id != 0) {
      item.enabled = host.IsChromiumCommandEnabled(window_id, row.enabled_idc);
    }
    if (std::string(row.id) == app_menu_id::kAgentAutoview) {
      // Ticked while the preference is on, grey while agents are not
      // allowed (Windows phi_app_menu.cc:480-486); it needs no page.
      item.enabled = data.autoview.available;
      item.checked = data.autoview.on;
    }
    if (std::string(row.id) == app_menu_id::kLayoutBalanced) {
      item.checked = data.layout_mode == LayoutMode::kBalanced;
    }
    if (std::string(row.id) == app_menu_id::kLayoutPerformance) {
      item.checked = data.layout_mode == LayoutMode::kPerformance;
    }
    if (std::string(row.id) == app_menu_id::kToggleSidebar) {
      // The sidebar hides in Balanced only.
      item.enabled = data.layout_mode == LayoutMode::kBalanced;
    }
    if (std::string(row.id) == app_menu_id::kToggleReaderView) {
      item.checked = data.reader_on;  // Mac :3749-3756.
      // No Reader View in a Peek: disabled while one shows.
      item.enabled = item.enabled && data.peek == 0;
    }
    items.push_back(std::move(item));
    if (std::string(row.id) == app_menu_id::kHistoryClosedHeading) {
      for (MenuItem& closed_row : ClosedRows(window_id, data.closed)) {
        items.push_back(std::move(closed_row));
      }
    } else if (std::string(row.id) == app_menu_id::kHistoryVisitedHeading) {
      for (MenuItem& visited_row : VisitedRows(window_id, data.visited)) {
        items.push_back(std::move(visited_row));
      }
    }
  }
  return items;
}

// The row of kRows with `id` as a menu item, enabled as the "..." menu
// would have it with no page (a Needs::kNothing row, which these are).
MenuItem TableRow(const char* id) {
  for (const Row& row : kRows) {
    if (std::string(row.id) == id) {
      return CommandRow(row.id, RowText(row), true, row.shortcut);
    }
  }
  return {};
}

}  // namespace

bool ProfileMenuOffersSignIn(bool supports_authentication, bool signed_in) {
  return supports_authentication && !signed_in;
}

MenuSpec BuildProfileButtonMenu(CommandHost& host,
                                int64_t window_id,
                                int x,
                                int y,
                                bool sign_in) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items = {
      CommandRow(app_menu_id::kDownloadList, i18n::T("profile.menu.downloads"),
                 window_id != 0 && host.IsChromiumCommandEnabled(
                                       window_id, kIdcShowDownloads)),
      CommandRow(app_menu_id::kManageExtensions,
                 i18n::T("profile.menu.extensions"), window_id != 0),
      Divider(),
      TableRow(app_menu_id::kNewTab),
      TableRow(app_menu_id::kNewIncognitoSpace),
      TableRow(app_menu_id::kNewIncognitoWindow),
      Divider(),
      TableRow(app_menu_id::kSettings),
  };
  if (sign_in) {
    // Mac AppController+Menu.swift:2472-2475: right after Settings, no
    // shortcut; enabled whenever it is listed (:4002-4004).
    menu.items.push_back(CommandRow(app_menu_id::kSignIn,
                                    i18n::T("profile.menu.signIn"), true, ""));
  }
  return menu;
}

MenuSpec BuildAppMenu(CommandHost& host,
                      int64_t window_id,
                      bool placeholder,
                      int x,
                      int y,
                      const std::vector<ClosedTab>& closed,
                      const std::vector<VisitedPage>& visited,
                      const SpacesMenuState& spaces,
                      const std::vector<ExtensionItem>& extensions,
                      const AutoviewMenuState& autoview,
                      bool can_split,
                      bool reader_on,
                      int64_t peek,
                      LayoutMode layout_mode) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items = BuildLevel(host, window_id, placeholder, nullptr,
                          {closed, visited, spaces, extensions, autoview,
                           can_split, reader_on, peek, layout_mode});
  return menu;
}

namespace {
constexpr char kDeleteProfilePrefix[] = "app_delete_profile:";
}  // namespace

std::string DeleteProfileItemId(const std::string& profile_id) {
  return kDeleteProfilePrefix + profile_id;
}

bool ParseDeleteProfileItemId(const std::string& id, std::string* profile_id) {
  const std::string prefix = kDeleteProfilePrefix;
  if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  *profile_id = id.substr(prefix.size());
  return true;
}

namespace {
constexpr char kClosedPrefix[] = "app_closed:";
}  // namespace

std::string ClosedTabItemId(int64_t session_id) {
  return kClosedPrefix + base::NumberToString(session_id);
}

bool ParseClosedTabItemId(const std::string& id, int64_t* session_id) {
  const std::string prefix = kClosedPrefix;
  if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  int64_t value = 0;
  for (size_t i = prefix.size(); i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9' || value > (INT64_MAX - 9) / 10) {
      return false;
    }
    value = value * 10 + (id[i] - '0');
  }
  if (value < 1) {
    return false;
  }
  *session_id = value;
  return true;
}

namespace {
constexpr char kVisitedPrefix[] = "app_visited:";
}  // namespace

std::string VisitedItemId(size_t index) {
  return kVisitedPrefix + base::NumberToString(index);
}

bool ParseVisitedItemId(const std::string& id, size_t* index) {
  const std::string prefix = kVisitedPrefix;
  if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  size_t value = 0;
  for (size_t i = prefix.size(); i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9' || value > 100000) {
      return false;
    }
    value = value * 10 + static_cast<size_t>(id[i] - '0');
  }
  *index = value;
  return true;
}

bool ParseExtensionItemId(const std::string& id, std::string* extension_id) {
  const std::string prefix = kExtensionPrefix;
  if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  *extension_id = id.substr(prefix.size());
  return true;
}

bool ResolveAppMenuItem(const std::string& id, AppMenuAction* out) {
  if (id.empty()) {
    return false;
  }
  if (id == app_menu_id::kNextSpace || id == app_menu_id::kPreviousSpace) {
    if (out) {
      *out = Client(id == app_menu_id::kNextSpace ? Command::kNextSpace
                                                  : Command::kPreviousSpace);
    }
    return true;
  }
  if (id == app_menu_id::kUrlRules) {
    if (out) {
      *out = Client(Command::kOpenUrlRules);
    }
    return true;
  }
  if (id == app_menu_id::kDownloadList) {
    if (out) {
      *out = Client(Command::kShowDownloads);
    }
    return true;
  }
  for (const Row& row : kRows) {
    if (!row.separator && !row.submenu && row.needs != Needs::kNever &&
        id == row.id) {
      if (out) {
        *out = row.action;
      }
      return true;
    }
  }
  return false;
}

bool ActsOnReaderPage(int idc) {
  switch (idc) {
    case kIdcPrint:
    case kIdcFind:
    case kIdcZoomPlus:
    case kIdcZoomNormal:
    case kIdcZoomMinus:
    case kIdcSavePage:
    case kIdcDevTools:
      return true;
    default:
      return false;
  }
}

}  // namespace phi_client
