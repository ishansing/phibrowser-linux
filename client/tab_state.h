// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TAB_STATE_H_
#define CLIENT_TAB_STATE_H_

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"

namespace phi_client {

// The tab list and the navigation state of one window, as the client keeps
// them for the shell page: owned copies of what the framework's
// WindowSnapshotView points at (a view is valid only for the call that
// delivered it, phi_framework_api.h rules 5 and 6). The page's slices `tabs`
// and `nav` (protocol/README.md) are written from these. The shape follows
// the Windows client's live tab (phibrowser-win/client/phi_sidebar_model.h:
// 91-102): a stable integer id and the flags the rows show.

// One row. `id` is TabSnapshotView::id (the framework's stable tab id).
struct TabItem {
  int32_t id = 0;
  std::string title;
  // The committed address: what is stored, bound and compared.
  std::string url;
  // TabSnapshotView::visible_url: the address the tab is showing, which has
  // the one a navigation is loading before the server answers. For the page
  // to show, never to store.
  std::string visible_url;
  // TabSnapshotView::tag, the client's own mark on the tab: the guid of the
  // pinned record the tab is bound to, "" for none. Never sent to the page.
  std::string tag;
  bool active = false;
  bool loading = false;
  bool unloaded = false;  // A discarded tab (TabSnapshotView::unloaded).
  bool audible = false;
  bool muted = false;  // TabSnapshotView::audio_muted.
  // 0: no favicon yet. Otherwise a revision that changes when the pixels do
  // (TabModel), so the page's cache of /favicon/<id>/<favicon>.png holds.
  uint32_t favicon = 0;
  // TabSnapshotView::group_id: the id of the tab group the tab is in, "" for
  // none. Chromium keeps the members of a group next to each other
  // (TabStripModel::EnsureGroupContiguity).
  std::string group_id;
  // TabSnapshotView::split_id: the id of the split view the tab is a pane of,
  // "" for none. A split is Chromium's own; the client keeps none of it.
  std::string split_id;
  // The client's own mark, not the framework's: an agent drives the tab
  // (AgentDriveTable::IsDriven), so its row shows the
  // agent badge (Mac TabViewModel.swift:37-60). Set by the
  // controller before the rows are sent (MarkDrivenTabs).
  bool agent = false;

  friend bool operator==(const TabItem&, const TabItem&) = default;
};

// One split view of the window (SplitSnapshotView): its panes' tab ids in
// slot order (two to four; slot 0 is the left pane of a side-by-side split,
// the top one of a stacked one) and its layout.
struct TabSplit {
  std::string id;
  bool horizontal = false;  // SplitLayout::kHorizontal: stacked panes.
  std::vector<int32_t> tabs;

  friend bool operator==(const TabSplit&, const TabSplit&) = default;
};

// One tab group of the window (GroupSnapshotView). A group is Chromium's own;
// the client keeps no state of it (Mac BrowserState.swift:6204-6208).
struct TabGroup {
  std::string id;
  std::string title;  // "" until the user names it.
  phi_framework::TabGroupColor color = phi_framework::TabGroupColor::kGrey;
  bool collapsed = false;

  friend bool operator==(const TabGroup&, const TabGroup&) = default;
};

// What every Copy Link puts on the clipboard for the address `url`: chrome://
// shows as phi://, anything else as it is (Mac
// URLProcessor.phiBrandEnsuredUrlString, URLProcessor.swift:79-83, applied by
// BrowserState.swift:2139-2151, Tab+Sidebar.swift:1135 and
// BookmarkModel+Sidebar.swift:372).
std::string CopyLinkText(const std::string& url);

// The split of `splits` that the tab `tab` is a pane of; null when it is in
// none. The pointer is into `splits`.
const TabSplit* FindSplitOfTab(const std::vector<TabSplit>& splits,
                               int32_t tab);

// NavStateView of the active tab, whatever kind it is (normal, pinned,
// bookmark); `url` is "" when there is no tab.
struct NavState {
  std::string url;
  // What Copy Link copies for the active tab (CopyLinkText of its committed
  // url, as the tab row menu); "" when there is nothing to copy.
  std::string copy_url;
  std::string title;
  // The "Not secure" cue: "http", "cert" or "" (NotSecureFromSiteMenu).
  std::string not_secure;
  bool can_go_back = false;
  bool can_go_forward = false;
  bool loading = false;
  // Whether the sidebar address bar offers Reader View for the active tab
  // (ReaderOffer). Set by the controller when it sends the
  // slice, not by CopyWindowSnapshot.
  bool reader = false;
  // The colour the web header takes for the active tab, "#rrggbb", or ""
  // for none (ActivePageColor; while a Peek is shown still the
  // opener's).
  std::string page_color;
  // The active tab's main-frame load progress, 0 to 1 (PhiFramework
  // Delegate::OnTabLoadProgress); 1 while none was reported (Mac
  // Tab.loadingProgress, Tab.swift:76) and while a Peek is shown. Set
  // by the controller when it sends the slice, not by CopyWindowSnapshot.
  double progress = 1.0;

  friend bool operator==(const NavState&, const NavState&) = default;
};

// What a window snapshot says about its tabs, in strip order.
struct TabsSnapshot {
  std::vector<TabItem> items;
  // The window's tab groups (every snapshot carries them, whatever its reason).
  std::vector<TabGroup> groups;
  // The window's split views (every snapshot carries them).
  std::vector<TabSplit> splits;
  // split_fractions[i]: the pane shares of splits[i] in slot order
  // (SplitSnapshotView::fractions; `ratio` is the first). Kept out of
  // TabSplit, which the window's state compares: a divider drag would
  // otherwise send the page a tab list.
  std::vector<std::vector<double>> split_fractions;
  NavState nav;
  // The framework's active tab was a surface (a Reader View page still in
  // the origin's strip): `nav` is the origin's url and title
  // only, not the page the framework described.
  bool nav_of_surface = false;
};

// What the framework's site menu (PhiFramework::SiteMenuJson) says about the
// active page, as the "Not secure" cue: "http" when its security is
// "insecure" (plain http off this machine), "cert" when that page is https (a
// certificate error), "" otherwise. The Windows client's reading
// (phibrowser-win phi_shell_window.cc RefreshPageSecurity); Mac has no cue.
std::string NotSecureFromSiteMenu(const char* json);

// The page colour the web header takes for the window's active tab (Mac
// WebContentHeader.swift:567-583): the framework's colour of that tab
// (TabSnapshotView::has_page_color) as "#rrggbb", or "" when it has none, is
// in a split (:572), is the new tab page (:573-578, Tab.swift:1238-1244) or
// is a surface (its origin is then shown, whose colour is not the surface's).
std::string ActivePageColor(const phi_framework::WindowSnapshotView& view);

// Copies the tabs and the navigation state out of `snapshot`. Every
// `favicon` is 0 (the pixels are not in a snapshot). Null strings read as "".
// A tab whose surface is not kContent (a Reader View page the framework has
// not moved out yet) is no row; when it is the active tab, its origin is
// (phi_framework_impl.cc:986-991: "never a sidebar row; the client selects
// its origin instead"; Mac BrowserState.swift:4999-5053).
TabsSnapshot CopyWindowSnapshot(const phi_framework::WindowSnapshotView& view);

// The name of a tab of an Incognito Space that is on the new tab page and has
// no title of its own: Chromium titles that page "New Tab" for the Space's
// off-the-record profile (new_tab_ui.cc), where Mac names it "New Incognito
// Tab" (Tab.swift:721-723, :735-741). Renames those tabs, and the title of
// the active page the same way; a real page title, another page and a title
// stored for the tab are left alone.
void NameIncognitoNewTabs(TabsSnapshot* snapshot);

// Names "History" every tab whose visible address is on the History route
// (Mac Tab.swift:531-538, BrowserState.swift:3735-3737, :6953; no Incognito
// guard on Mac either). A pinned or bookmark record's title still wins where
// a row shows one (shell_json.cc AppendPinCell).
void NameHistoryTabs(TabsSnapshot* snapshot);

// Names "All Downloads" every tab whose visible address is on the downloads
// route, the title of Mac's All Downloads list (AllDownloadsListView.swift:
// 286), which the client's page shows there. Only where that page is shown:
// not off the record, where Chromium's page keeps its own title.
void NameDownloadsTabs(TabsSnapshot* snapshot);

}  // namespace phi_client

#endif  // CLIENT_TAB_STATE_H_
