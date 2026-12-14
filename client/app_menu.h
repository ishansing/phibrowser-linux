// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_APP_MENU_H_
#define CLIENT_APP_MENU_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "client/agent_autoview.h"
#include "client/command_host.h"
#include "client/extension_list.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/recent_history.h"
#include "client/space_model.h"

namespace phi_client {

// The "..." app menu as data: one table of rows (id, label, shortcut label,
// submenu, the command it runs, when it is enabled) and the dispatcher that
// maps a chosen id to a client command or a Chromium command id.
//
// Contents: the root rows, Windows' grouping into submenus
// (phi_app_menu.cc:202-283), the Chromium items that are in,
// Settings (Windows' place, phi_app_menu.cc:258), About Phi (after
// Settings, no Help submenu on Linux) and Downloads
// (Windows' place, phi_app_menu.cc:241), the Spaces submenu
// (Mac's Spaces menu) and the Extensions submenu
// (Windows' place after Downloads, :242), New Incognito
// Window. Not in the menu: Clear browsing data,
// Bookmark manager, sign-out (Mac AccountSettingViewController.swift:224-225).

namespace app_menu_id {
inline constexpr char kNewTab[] = "app_new_tab";
// Windows' place, right after New Tab (phi_app_menu.cc:223-225).
inline constexpr char kSplitWithNewTab[] = "app_split_with_new_tab";
inline constexpr char kNewWindow[] = "app_new_window";
// Windows' place after New Window (phi_app_menu.cc:227-228).
inline constexpr char kNewIncognitoWindow[] = "app_new_incognito_window";
inline constexpr char kNewIncognitoSpace[] = "app_new_incognito_space";
inline constexpr char kReopenClosedTab[] = "app_reopen_tab";
inline constexpr char kSearchTabs[] = "app_search_tabs";
// The Spaces submenu and the rows of it that no other menu has. Its other
// rows carry the ids of the sidebar's menus (menu_specs.h), so the code that
// runs those runs these.
inline constexpr char kSpaces[] = "app_spaces";
inline constexpr char kNextSpace[] = "app_next_space";
inline constexpr char kPreviousSpace[] = "app_previous_space";
inline constexpr char kUrlRules[] = "app_url_rules";
inline constexpr char kDeleteProfiles[] = "app_delete_profiles";
inline constexpr char kNoProfiles[] = "app_no_profiles";
inline constexpr char kHistory[] = "app_history";
inline constexpr char kBack[] = "app_back";
inline constexpr char kHistoryClosedHeading[] = "app_history_closed";
inline constexpr char kHistoryVisitedHeading[] = "app_history_visited";
inline constexpr char kForward[] = "app_forward";
inline constexpr char kShowHistory[] = "app_show_history";
inline constexpr char kViewArchive[] = "app_view_archive";
inline constexpr char kBookmarkTab[] = "app_bookmark_tab";
inline constexpr char kDownloads[] = "app_downloads";
inline constexpr char kExtensions[] = "app_extensions";
inline constexpr char kManageExtensions[] = "app_manage_extensions";
// The profile button's menu only: its "Download
// List" row, which runs what the "..." menu's Downloads row runs.
inline constexpr char kDownloadList[] = "app_download_list";
// ... and its "Sign in" row, a guest's only.
inline constexpr char kSignIn[] = "app_sign_in";
inline constexpr char kZoom[] = "app_zoom";
inline constexpr char kZoomIn[] = "app_zoom_in";
inline constexpr char kZoomOut[] = "app_zoom_out";
inline constexpr char kZoomReset[] = "app_zoom_reset";
inline constexpr char kPrint[] = "app_print";
inline constexpr char kFind[] = "app_find";
// Windows' place after Find (phi_app_menu.cc:250-252).
inline constexpr char kToggleReaderView[] = "app_toggle_reader";
// The layout mode's submenu and its two rows (Windows' place, right
// before More Tools, phi_app_menu.cc:261-262).
inline constexpr char kLayoutMode[] = "app_layout_mode";
inline constexpr char kLayoutBalanced[] = "app_layout_balanced";
inline constexpr char kLayoutPerformance[] = "app_layout_performance";
// Mac's View row Toggle Sidebar, after the layout rows (Mac's order,
// AppController+Menu.swift:508-560).
inline constexpr char kToggleSidebar[] = "app_toggle_sidebar";
inline constexpr char kMoreTools[] = "app_more_tools";
inline constexpr char kSavePage[] = "app_save_page";
inline constexpr char kTaskManager[] = "app_task_manager";
inline constexpr char kViewSource[] = "app_view_source";
inline constexpr char kDevTools[] = "app_dev_tools";
// After Developer Tools in More Tools (Windows' place in its
// Tools submenu, phi_app_menu.cc:333).
inline constexpr char kAgentAutoview[] = "app_agent_autoview";
inline constexpr char kSettings[] = "app_settings";
inline constexpr char kAbout[] = "app_about";
inline constexpr char kQuit[] = "app_quit";
}  // namespace app_menu_id

// What a chosen item runs.
struct AppMenuAction {
  enum class Kind {
    kClient,    // `command`, run as its shortcut would
    kChromium,  // ExecuteChromiumCommand(`idc`)
  };
  Kind kind = Kind::kClient;
  Command command = Command::kNewTab;
  int idc = 0;
};

// What the Spaces submenu lists, read as the menu opens: the Spaces of this
// Phi window in the strip's order, the one it shows, and the client's
// profiles. With no Space (Spaces off) there is no submenu.
struct SpacesMenuState {
  std::vector<SpaceInfo> spaces;
  std::string current;
  std::vector<ProfileInfo> profiles;
};

// The menu at (x, y). `window_id` is the instance the commands act on (0:
// none); `placeholder` is an empty Phi window (Mac disables the page commands
// there, AppController+Menu.swift:3559-3587). A Chromium row is enabled when
// the framework says so (IsChromiumCommandEnabled). `can_split` is whether
// the current tab can take a new pane beside it (Split with New Tab).
//
// `closed` are the recently closed tabs the History submenu lists under its
// "Recently Closed" heading; the caller reads them when the menu opens
// and passes at most kRecentlyClosedMenuCount. `visited` are the pages under
// "Recently Visited" (at most kRecentVisitedMenuCount); a row's id says its
// index in the list.
//
// `extensions` are the rows of the Extensions submenu: the list the client
// keeps for the instance, in its order. `reader_on` ticks
// "Toggle Reader View": the extension reports Reader active for the tab the
// commands act on. `peek` is the Peek Browser the window
// shows (0: none; Mac pageCommandTarget, BrowserState.swift:4851-4870): the
// rows of ActsOnReaderPage and View Source are asked of it, and Reader View
// is disabled while it shows. `layout_mode` is the mode the "Layout Mode"
// submenu ticks.
MenuSpec BuildAppMenu(CommandHost& host,
                      int64_t window_id,
                      bool placeholder,
                      int x,
                      int y,
                      const std::vector<ClosedTab>& closed = {},
                      const std::vector<VisitedPage>& visited = {},
                      const SpacesMenuState& spaces = {},
                      const std::vector<ExtensionItem>& extensions = {},
                      const AutoviewMenuState& autoview = {},
                      bool can_split = false,
                      bool reader_on = false,
                      int64_t peek = 0,
                      LayoutMode layout_mode = kDefaultLayoutMode);

// The menu of the sidebar footer's profile button at (x, y):
// Mac's rows (populateProfileMenu,
// AppController+Menu.swift:2435-2455) without Manage Bookmarks (Linux has no
// bookmark manager page), each running the "..." menu's command with its
// shortcut text. A row is enabled as the "..." menu's row of the same kind
// is. `sign_in`: the user is not signed in, and the menu ends with "Sign in"
// (Mac :2472-2475).
MenuSpec BuildProfileButtonMenu(CommandHost& host,
                                int64_t window_id,
                                int x,
                                int y,
                                bool sign_in);

// Whether the profile menu ends with "Sign in": only in a build that can sign
// in, and only for a user who is not signed in (Mac AppController+Menu.swift:
// 2470, :4007). An open-source build has no sign-in.
bool ProfileMenuOffersSignIn(bool supports_authentication, bool signed_in);

// The id of the Delete Profile row of a profile, and its inverse: false for
// any other id.
std::string DeleteProfileItemId(const std::string& profile_id);
bool ParseDeleteProfileItemId(const std::string& id, std::string* profile_id);

// The id of the History row for a closed tab, and its inverse: false for any
// other id, and for a session id that is not a positive number that fits.
std::string ClosedTabItemId(int64_t session_id);
bool ParseClosedTabItemId(const std::string& id, int64_t* session_id);

// The same for a visited row: the index in the list the menu was built from.
std::string VisitedItemId(size_t index);
bool ParseVisitedItemId(const std::string& id, size_t* index);

// The extension's id of an Extensions submenu row; false for any other id.
bool ParseExtensionItemId(const std::string& id, std::string* extension_id);

// What `id` runs; false for an id that is no command row (a submenu, a
// separator, anything unknown).
bool ResolveAppMenuItem(const std::string& id, AppMenuAction* out);

// Whether the menu's Chromium command `idc` is one of Chromium's page
// commands, which act on the reader page while the target tab's Reader is
// open (Mac's list, BrowserState.swift:
// 4801-4815: Print, Find, Zoom, Save Page, View Source, Developer Tools).
bool ActsOnReaderPage(int idc);

}  // namespace phi_client

#endif  // CLIENT_APP_MENU_H_
