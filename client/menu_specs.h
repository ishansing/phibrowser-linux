// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_MENU_SPECS_H_
#define CLIENT_MENU_SPECS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/footer_buttons.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

// The context menus' contents as data, from state alone. Ids are stable;
// the caller holds the target and acts when the id comes back.
//
// Left out on purpose: Bookmark All Tabs. The pinned cell's Edit... (name and
// address box) is not done (30); the "Edit Pinned Tab" submenu keeps Mac's
// shape with Replace Saved URL only.

namespace menu_id {
// The tab menu.
inline constexpr char kPin[] = "pin";
// A split's pin row, a pinned split cell's unpin row.
inline constexpr char kPinSplit[] = "pin_split";
inline constexpr char kUnpinSplit[] = "unpin_split";
inline constexpr char kDuplicate[] = "duplicate";
inline constexpr char kNewTabGroup[] = "new_tab_group";
// The one split row of a tab that is in no split.
inline constexpr char kSplitWithCurrent[] = "split_with_current";
inline constexpr char kOpenAsSplit[] = "open_as_split";
// The split's menu. "copy_pane:" + the pane's slot.
inline constexpr char kDuplicateSplit[] = "duplicate_split";
inline constexpr char kCopyPanePrefix[] = "copy_pane:";
inline constexpr char kReversePanes[] = "reverse_panes";
// The focused pane one slot towards the first or the last.
inline constexpr char kMovePaneBack[] = "move_pane_back";
inline constexpr char kMovePaneForward[] = "move_pane_forward";
inline constexpr char kConvertSplit[] = "convert_split";
inline constexpr char kRemoveFromSplit[] = "remove_from_split";
inline constexpr char kCloseSplit[] = "close_split";
inline constexpr char kAddToGroup[] = "add_to_group";
inline constexpr char kMoveToGroup[] = "move_to_group";
// "group_pick:" + the group's id, in the Add to Group / Move to Group submenu.
inline constexpr char kGroupPickPrefix[] = "group_pick:";
inline constexpr char kMoveToNewGroup[] = "move_to_new_group";
inline constexpr char kRemoveFromGroup[] = "remove_from_group";
inline constexpr char kCopyLink[] = "copy_link";
inline constexpr char kMoveToSpace[] = "move_to_space";
// "move:" + the target Space's id, in the Move to Space submenu.
inline constexpr char kMovePrefix[] = "move:";
inline constexpr char kClose[] = "close";
inline constexpr char kCloseOthers[] = "close_others";
inline constexpr char kCloseAbove[] = "close_above";
inline constexpr char kCloseBelow[] = "close_below";
// Linux only (issue #7): no Mac row; the framework has no discard call, so
// the controller unloads by restoring an unloaded tab and closing the page.
inline constexpr char kUnloadTab[] = "unload_tab";
// "Layout Mode" of the empty area's menu and its rows.
inline constexpr char kLayoutMode[] = "layout_mode";
inline constexpr char kLayoutBalanced[] = "layout_balanced";
inline constexpr char kLayoutPerformance[] = "layout_performance";
// "Bottom Buttons" of the empty area's menu and its rows.
inline constexpr char kBottomButtons[] = "bottom_buttons";
inline constexpr char kFooterProfile[] = "footer_profile";
inline constexpr char kFooterDownloads[] = "footer_downloads";
inline constexpr char kFooterFeedback[] = "footer_feedback";
// The group header's menu. "group_color:" + the colour's name, in Change
// Color's submenu.
inline constexpr char kGroupNewTab[] = "group_new_tab";
inline constexpr char kGroupRename[] = "group_rename";
inline constexpr char kGroupColor[] = "group_color";
inline constexpr char kGroupColorPrefix[] = "group_color:";
inline constexpr char kGroupCollapse[] = "group_collapse";
inline constexpr char kGroupUngroup[] = "group_ungroup";
inline constexpr char kGroupClose[] = "group_close";
inline constexpr char kGroupCloseAbove[] = "group_close_above";
inline constexpr char kGroupCloseBelow[] = "group_close_below";
// The bookmark items: Add to Bookmark, Add to Folder > (the folders by
// "folder:" + guid, nested folders as nested submenus, then New Folder).
inline constexpr char kAddBookmark[] = "add_bookmark";
inline constexpr char kAddToFolder[] = "add_to_folder";
inline constexpr char kFolderPrefix[] = "folder:";
inline constexpr char kNewFolderForTab[] = "folder_new";
// The split's bookmark rows (Mac Tab+Sidebar.swift:
// 324-369): the split as one bookmark at the top level, in a folder
// (kSplitFolderPrefix + guid) or in a new folder.
inline constexpr char kAddSplitBookmark[] = "add_split_bookmark";
inline constexpr char kAddSplitToFolder[] = "add_split_to_folder";
inline constexpr char kSplitFolderPrefix[] = "split_folder:";
inline constexpr char kNewFolderForSplit[] = "split_folder_new";
// A bookmark row's menu and a folder row's.
inline constexpr char kBookmarkRename[] = "bm_rename";
inline constexpr char kEditBookmark[] = "edit_bookmark";
// "Edit..." of that submenu.
inline constexpr char kEditBookmarkItem[] = "edit_bookmark_item";
inline constexpr char kOpenInNewTab[] = "open_in_new_tab";
inline constexpr char kCloseTab[] = "close_tab";
inline constexpr char kBookmarkDelete[] = "bm_delete";
inline constexpr char kNewNestedFolder[] = "new_nested_folder";
// The pinned cell's menu.
inline constexpr char kUnpin[] = "unpin";
inline constexpr char kPinChangeIcon[] = "pin_change_icon";
inline constexpr char kEditPinned[] = "edit_pinned";
// "Edit..." of that submenu.
inline constexpr char kEditPinnedItem[] = "edit_pinned_item";
inline constexpr char kReplaceSavedUrl[] = "replace_saved_url";
// The menu of the empty area.
inline constexpr char kNewFolder[] = "new_folder";
inline constexpr char kNewTab[] = "new_tab";
inline constexpr char kReopenClosedTab[] = "reopen_closed_tab";
inline constexpr char kNewSpace[] = "new_space";
inline constexpr char kRenameSpace[] = "rename_space";
inline constexpr char kChangeIcon[] = "change_icon";
inline constexpr char kEditTheme[] = "edit_theme";
inline constexpr char kDeleteSpace[] = "delete_space";
// Only while an Incognito Space is current (incognito-space 02).
inline constexpr char kCloseIncognitoSpace[] = "close_incognito_space";
// Change Profile: "change_profile:" + the profile's id, in its submenu.
inline constexpr char kChangeProfile[] = "change_profile";
inline constexpr char kChangeProfilePrefix[] = "change_profile:";
// The "..." menu: "space:" + the Space's id.
inline constexpr char kSpacePrefix[] = "space:";
// The New Space form's Profile menu: "profile:" + the profile's id, then
// New Profile....
inline constexpr char kProfilePrefix[] = "profile:";
inline constexpr char kNewProfile[] = "new_profile";
// The agent notification card's menu.
inline constexpr char kNotificationPopup[] = "notification_popup";
inline constexpr char kNotificationMute[] = "notification_mute";
}  // namespace menu_id

// The group header's menu (Mac TabGroupSidebarItem.swift:71-143): New Tab in
// Group | Rename Group, Change Color > (the nine colours, each with its
// swatch, the group's checked), Collapse Group or Expand Group | Ungroup,
// Close Group, then Mac's two direction rows (:145-156) with `tabs` (the
// normal list) for when each is enabled. No key hints: Linux binds none.
MenuSpec BuildGroupMenu(const TabGroup& group,
                        const std::vector<TabItem>& tabs,
                        int x,
                        int y);

// What a header shows for a group with no title of its own: "<Colour> (U+00B7)
// N tabs" for its `count` tabs (Mac WebContentGroupInfo.displayTitle,
// WebContentGroupInfo.swift:49-54).
std::string GroupAutoName(const TabGroup& group, int count);

// Whether `name` is one of the nine colour names the interface takes.
bool IsGroupColorName(const std::string& name);

// The ids of the tabs each close item closes, in strip order. Mac's "normal"
// tabs are the unpinned ones that are not bookmark-backed
// (BrowserState.ordinaryTabCloseCandidates, BrowserState.swift:6385-6397).
// Empty when `tab_id` is not listed.
// A split is one unit (:6449-6492): the pressed tab's whole split stays, a
// split in the range goes whole, and a split with one pane listed is left out
// (and anchors no directional close).
std::vector<int32_t> TabsClosedByOthers(const std::vector<TabItem>& tabs,
                                        int32_t tab_id);
std::vector<int32_t> TabsClosedAbove(const std::vector<TabItem>& tabs,
                                     int32_t tab_id);
std::vector<int32_t> TabsClosedBelow(const std::vector<TabItem>& tabs,
                                     int32_t tab_id);
// The group header's rows: every member of `group` is the anchor, so the
// group's whole range stays (Mac directionalTabCloseCandidates,
// BrowserState.swift:6470-6494). Empty when the group has no listed member.
std::vector<int32_t> TabsClosedAboveGroup(const std::vector<TabItem>& tabs,
                                          const std::string& group);
std::vector<int32_t> TabsClosedBelowGroup(const std::vector<TabItem>& tabs,
                                          const std::string& group);

// The most panes a split holds (Mac SplitGroup.maxPaneCount,
// BrowserState+Split.swift:111; Chromium's split_tabs::kMaxSplitPaneCount).
inline constexpr size_t kMaxSplitPanes = 4;

// Where "Split with Current" puts the pressed tab `tab` (Mac Tab.swift:
// 898-925 splitActionRoute, TabSplitActionRoute.resolve :1023-1036, for a
// pressed tab that is not the focused one). `active` is the active tab: one
// of `normal_tabs` or a pane of `pinned_focus`; 0 when there is no route (the
// row is then "Open as Split"). `split` "": the two are paired
// (.splitWithFocused). Otherwise the active tab is a pane of `split`, which has
// room and every pane in `normal_tabs` or `pinned_focus`, and the pressed tab
// joins it as pane `slot`, right after the active pane (.joinFocusedSplit).
// `pinned_focus` holds the active tab when it is a pinned tab in no split, or
// the panes of the live pinned split it is one of, else nothing: they are
// not in the normal list, yet Mac routes to them
// (Tab.swift:906-920 asks the list of every tab); the pressed tab is never one
// of them.
struct SplitRoute {
  int32_t active = 0;
  std::string split;
  int slot = 0;
};
SplitRoute RouteSplitWithCurrent(const std::vector<TabItem>& normal_tabs,
                                 const std::vector<TabSplit>& splits,
                                 int32_t tab,
                                 const std::vector<TabItem>& pinned_focus = {});

// Takes the items with one of `ids` out of `menu` (at any depth), then the
// separators that would be first, last or next to another.
void RemoveMenuItems(MenuSpec* menu, const std::vector<std::string>& ids);

// A tab's menu at (x, y). `bookmarks` is the Space's tree, for Add to Folder.
// `groups` are the window's tab groups (the group rows, Mac Tab+Sidebar.swift:
// 813-902); a group's order in the submenus is its first member's place in
// `tabs`. `other_spaces` are the Spaces but the window's
// current one, in list order; with none there is no Move to Space. `splits`
// are the window's splits, and `pinned_focus` the pinned tab or the panes of
// the live pinned split with the focus (RouteSplitWithCurrent), for the route
// of the split row only. An empty
// menu (no items) when `tab_id` is not in `tabs`, and for a tab of a split,
// whose menu is BuildSplitMenu's.
MenuSpec BuildTabMenu(const std::vector<TabItem>& tabs,
                      int32_t tab_id,
                      const std::vector<SpaceInfo>& other_spaces,
                      int x,
                      int y,
                      const std::vector<BookmarkNode>& bookmarks = {},
                      const std::vector<TabGroup>& groups = {},
                      const std::vector<TabSplit>& splits = {},
                      const std::vector<TabItem>& pinned_focus = {});

// The menu of the tab `tab_id`, a pane of `split`, at (x, y) (Mac
// Tab+Sidebar.swift:127-281, :408-415, :451-474): Duplicate Split, one Copy
// URL row for each pane | Reverse Panes (a pair) or Move Focused Pane Left /
// Right (Up / Down when stacked; three or four panes, each grey when the
// window's active tab is no pane of `split` or is at that end), Convert to
// the other layout, Remove from Split, Close Split | the group rows of the
// tab's menu | Close, Close Other Tabs, Close Tabs Above, Close Tabs Below. The
// group and close rows are the tab menu's own, for `tab_id` in `normal` with
// `groups`; a pane that `normal` has not keeps Close alone. Unless every pane
// has an address, Duplicate and Copy Link of `tab_id` stand in for the first
// rows (:116-127). `tabs` are every tab of the Browser (a pane need not be in
// the normal list). An empty menu when `tab_id` is not in `tabs`.
MenuSpec BuildSplitMenu(const TabSplit& split,
                        const std::vector<TabItem>& tabs,
                        const std::vector<TabItem>& normal,
                        int32_t tab_id,
                        int x,
                        int y,
                        const std::vector<TabGroup>& groups = {},
                        const std::vector<BookmarkNode>& bookmarks = {});

// The slot of `split`'s focused pane: the active tab of `tabs` when it is a
// pane of `split` (Mac Tab+Sidebar.swift:226-228); split.tabs.size() when
// none is.
size_t FocusedSlot(const TabSplit& split, const std::vector<TabItem>& tabs);

// The panes of `split` that `tabs` holds, in the order "Close" and "Close
// Split" close them: the ones that are not active first (Mac's Close,
// SpaceSessionController+Actions.swift:643-651; its Close Split closes them
// as one batch; Linux uses the same order for both).
std::vector<int32_t> SplitPanesInCloseOrder(const TabSplit& split,
                                            const std::vector<TabItem>& tabs);

// The menu of a pinned cell at (x, y) (Mac Tab+Sidebar.swift:99-458):
// Unpin, Duplicate, Copy Link | Change Icon..., Edit Pinned Tab >
// Replace Saved URL with Current (grey while the page is on the saved URL) |
// Close (only while open), Close Other Tabs (grey without a normal tab).
// Copy Link's text is the page's URL while open, else the saved one.
MenuSpec BuildPinnedMenu(const PinCell& cell,
                         bool can_replace_url,
                         bool has_normal_tabs,
                         int x,
                         int y,
                         const std::vector<BookmarkNode>& bookmarks = {});

// The menu of a pinned split's cell at (x, y), `panes` its panes' cells in
// the cell's order, two to four (Mac Tab+Sidebar.swift:79-97, :143-191,
// :255-294, :456-463): Unpin Split, a copy row for each pane (a pair's Left
// / Right, Top / Bottom when stacked; "Copy Pane N URL" for three or four;
// each the page's URL while open, else the saved one) | Convert to Vertical
// Split while side by side, Convert to Horizontal Split while stacked |
// Close (while a pane is open), Close Other Tabs (grey without a normal
// tab). The layout is `live_horizontal`, the live split's of the first pane
// when it is in one, else the one the records keep.
MenuSpec BuildPinnedSplitMenu(const std::vector<PinCell>& panes,
                              bool has_normal_tabs,
                              int x,
                              int y,
                              std::optional<bool> live_horizontal = {});

// The menu of a bookmark or folder row at (x, y) (Mac
// BookmarkModel+Sidebar.swift:61-221): a bookmark's is Copy Link,
// Rename..., Edit Bookmark > Edit... and Replace Saved URL with Current
// (grey unless `can_replace_url`), Open in New Tab, Close Tab (only while
// open), Delete; a folder's is Rename... | New Nested Folder..., Delete.
// Change Icon and the Move / Clone to Space items are not built.
MenuSpec BuildBookmarkMenu(const BookmarkRow& row,
                           bool can_replace_url,
                           int x,
                           int y);

// The Change Profile entry of a Space's menus (Mac AppController+Menu.swift:
// 2309-2315, 2672-2688): a submenu with one row per profile of `profiles`
// in its order, by display name, `space_profile`'s row checked; every row
// usable only when `can_change_profile` (not for the default Space or an
// Incognito Space, :3869-3876, :3888-3897).
MenuItem ChangeProfileItem(const std::vector<ProfileInfo>& profiles,
                           const std::string& space_profile,
                           bool can_change_profile);

// The menu of the sidebar's empty area. Delete Space is grey unless
// `can_delete` (more than one Space). Change Profile (ChangeProfileItem) lists
// `profiles` with `space_profile` checked, its rows usable only when
// `can_change_profile`. Reopen Closed Tab is grey unless `can_reopen`
// (Chromium says IDC_RESTORE_TAB is enabled: Mac TabAreaContextMenuHelper.
// swift:25-28, :147-160). The "Layout Mode" submenu (Mac :46-54,
// :279-294) follows the folder section: Balanced and Performance, `layout_mode`
// ticked (Comfortable is not built).
MenuSpec BuildAreaMenu(bool can_delete,
                       int x,
                       int y,
                       const std::vector<ProfileInfo>& profiles = {},
                       const std::string& space_profile = "",
                       bool can_change_profile = false,
                       bool can_reopen = true,
                       LayoutMode layout_mode = kDefaultLayoutMode);

// Ends the menu of the empty area: a separator and "Bottom Buttons", whose
// rows Profile, Downloads and, for a signed-in user, Feedback are ticked while
// `shown` has them (Mac TabAreaContextMenuHelper.swift:76-84, :236-278). No
// Memory or Chat row.
void AppendBottomButtonsRows(MenuSpec* menu, const FooterButtons& shown);

// One row per Space, in the list's order: icon, name, the profile's name,
// Ctrl+1..9, the current one ticked. The ids are kSpacePrefix + the Space's.
std::vector<MenuItem> SpaceRows(const std::vector<SpaceInfo>& spaces,
                                const std::string& current);

// The "..." menu of the Space strip: every Space (icon, name, Ctrl+1..9, the
// current one ticked), a separator, New Space.
MenuSpec BuildOverflowMenu(const std::vector<SpaceInfo>& spaces,
                           const std::string& current,
                           int x,
                           int y);

// The New Space form's Profile menu (Mac CreateSpacePanel.swift:252-262):
// every profile by its display name in the list's order, a separator, New
// Profile.... No row is ticked (Mac's are plain Buttons; the row's pill
// shows the choice).
MenuSpec BuildProfileMenu(const std::vector<ProfileInfo>& profiles,
                          int x,
                          int y);

// The agent notification card's menu (Mac
// NotificationCardMenuButton, NotificationMessageCardView.swift:374-401):
// Pop up, Mute, the current popup mode ticked.
MenuSpec BuildNotificationMenu(bool muted, int x, int y);

}  // namespace phi_client

#endif  // CLIENT_MENU_SPECS_H_
