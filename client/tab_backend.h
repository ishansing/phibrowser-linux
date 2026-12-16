// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TAB_BACKEND_H_
#define CLIENT_TAB_BACKEND_H_

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/png_encode.h"
#include "client/tab_state.h"

namespace phi_client {

// A favicon as the framework gives it: raw premultiplied BGRA, top-down
// (PhiFramework::TabFaviconBgraById), copied out of the framework's scratch
// buffer.
struct FaviconBitmap {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> bgra;  // width * height * 4 bytes.

  // Both sides in [1, kMaxPngSide] and the buffer the size they say: what
  // EncodePngFromBgra can take.
  bool Valid() const {
    if (width < 1 || height < 1 || width > kMaxPngSide ||
        height > kMaxPngSide) {
      return false;
    }
    return bgra.size() ==
           static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
  }
};

// A page OpenBackgroundTabs opens: its address and the title its tab shows
// until it loads.
struct PageToOpen {
  std::string url;
  std::string title;
};

// What the client needs of the framework to show and drive the tabs of one
// window: the narrow seam between the shell controller and PhiFramework
// (FrameworkTabBackend is the adapter, a fake the tests'). Every method is
// called on the browser UI thread and may call the client back before it
// returns (phi_framework_api.h, rules 1 and 5-6: a call can deliver
// OnWindowChanged synchronously in a fake, and scratch buffers die at the
// next call, so results are copies). `window` is a WindowId::value, tabs are
// TabId::value. The bool results are the framework's: false for an unknown
// window or tab, a disabled command or no framework yet.
// Where an address-bar suggestion opens (the framework's OmniboxDisposition).
enum class OmniboxDisposition { kCurrentTab, kNewForegroundTab, kSwitchToTab };

class TabBackend {
 public:
  virtual ~TabBackend() = default;

  // The window's current tabs and navigation state (PhiFramework::Snapshot),
  // every favicon 0. False for an unknown window; `*out` is then untouched.
  virtual bool Snapshot(int64_t window, TabsSnapshot* out) = 0;

  virtual bool ActivateTab(int64_t window, int32_t tab) = 0;
  virtual bool CloseTab(int64_t window, int32_t tab) = 0;
  // Opens a foreground tab at the end of the window's strip with `url` (the
  // framework's OpenTab; Mac createTab(url, focusAfterCreate: true)). The new
  // tab's id, 0 when it could not be opened.
  virtual int32_t OpenTab(int64_t window, const std::string& url) = 0;
  // Opens `url` as a foreground tab of the window, exempt from Space URL
  // routing for that one navigation (OpenTabBypassingSpaceRouting,
  // phi_framework_api.h:1166-1171): every re-open of a routed URL goes
  // through it or the in-place one below, since a plain open would be caught
  // by the same rule again.
  virtual void OpenTabBypassingRouting(int64_t window,
                                       const std::string& url) = 0;
  // Loads `url` in the window's active tab with the same exemption
  // (NavigateActiveTabBypassingSpaceRouting, :1173-1178); a window with no
  // active tab gets a new one.
  virtual void NavigateActiveTabBypassingRouting(int64_t window,
                                                 const std::string& url) = 0;
  // Moves the tab, WebContents intact, into the strip of `destination` where
  // it becomes the active tab (MoveTabToWindowById). False for an unknown
  // window or tab, another profile, or when it would empty the source.
  virtual bool MoveTabToWindow(int64_t window,
                               int32_t tab,
                               int64_t destination) = 0;
  // Brings the tab's mute state to `muted` (idempotent).
  virtual bool SetTabMuted(int64_t window, int32_t tab, bool muted) = 0;
  virtual bool GoBack(int64_t window) = 0;
  virtual bool GoForward(int64_t window) = 0;
  virtual bool Reload(int64_t window) = 0;
  virtual bool Stop(int64_t window) = 0;
  // Navigates the active tab to what the user typed, unread: the framework
  // decides between an address and a search.
  virtual void Navigate(int64_t window, const std::string& text) = 0;
  // Sets the client's mark on the tab (SetTabTagById): the guid of the
  // pinned record it is bound to, "" clears it. Session restore keeps it and
  // the framework's cross-site rule reads it.
  virtual bool SetTabTag(int64_t window,
                         int32_t tab,
                         const std::string& tag) = 0;
  // Loads `url` in the tab itself, also from another site (NavigateTabInPlace,
  // keep_current false).
  virtual bool NavigateTabInPlace(int64_t window,
                                  int32_t tab,
                                  const std::string& url) = 0;
  // Opens `url` as a background tab after the tab `after_tab` (0: first),
  // moving no focus: the framework's RestoreTabs with one page to restore
  // (phi_framework_api.h:1541-1552, the Mac's restoreTabs). The page is an
  // unloaded tab until it is selected. The new tab's id, 0 when the
  // framework made none.
  virtual int32_t OpenBackgroundTab(int64_t window,
                                    const std::string& url,
                                    const std::string& title,
                                    int32_t after_tab) = 0;
  // Opens `pages` in order as background tabs before the tab `before_tab`
  // (0: at the end of the strip), moving no focus: one RestoreTabs batch
  // (phi_framework_api.h:1667-1681, the Mac's openTabs, BrowserState.swift:
  // 6711-6719). Each is an unloaded tab until it is selected. Each page's new
  // tab id, in the order of `pages`, 0 for a page the framework did not open.
  virtual std::vector<int32_t> OpenBackgroundTabs(
      int64_t window,
      const std::vector<PageToOpen>& pages,
      int32_t before_tab) = 0;
  // Moves the tab to the end of the strip, ungrouped (MoveTabBefore with
  // anchor 0, which the ABI defines as the end; Mac insertIntoNormalTabOrder
  // at the end, BrowserState.swift:6531-6533).
  virtual bool MoveTabToEnd(int64_t window, int32_t tab) = 0;
  // Moves the tab, ungrouped, before the tab `anchor` (MoveTabBefore; a split
  // moves whole, and so does the anchor's split). False on an unknown id or a
  // refusal. PinnedActions puts an unpinned tab or split at the new-tab
  // position with it (Mac placeAtNewTabPosition, BrowserState.swift:5559-5563).
  virtual bool MoveTabBefore(int64_t window, int32_t tab, int32_t anchor) = 0;
  // The initial placement of a tab the client just opened, before `anchor`
  // (PlaceNewTabBefore, phi_framework_api.h:1884-1896, the Mac's
  // placeNewTabWithWindowId:tabId:beforeTabId:): not a user move, so the
  // opener relationships survive. False when the framework refuses (an
  // unknown id, a pinned, grouped or split tab, the anchor itself, an
  // agent's drive).
  virtual bool PlaceNewTabBefore(int64_t window,
                                 int32_t tab,
                                 int32_t anchor) = 0;
  // Moves the tab to stand right after `anchor`, in the group `group` ("" for
  // none): MoveTabAfter with that group named (a user move). False on an
  // unknown id or a refusal.
  virtual bool MoveTabAfter(int64_t window,
                            int32_t tab,
                            int32_t anchor,
                            const std::string& group) = 0;
  // Makes a split of two tabs (CreateSplitViewForTabs), stacked
  // (`horizontal`) or side by side: the framework makes `primary` the active
  // tab and orders the panes by their strip position. The new split's id, ""
  // when none was made (an unknown id, the same tab twice, a tab already
  // split, no framework).
  virtual std::string CreateSplit(int64_t window,
                                  int32_t primary,
                                  int32_t secondary,
                                  bool horizontal) = 0;
  // The split operations by the split's id string (the snapshot's
  // SplitSnapshotView id); each is one framework call. False for an unknown
  // window or split, an agent's drive or no framework.
  // Swaps the panes of a pair (SwapSplitView); the active tab stays active.
  virtual bool ReverseSplit(int64_t window, const std::string& split) = 0;
  // Stacked (`horizontal`) or side by side; the ratio stays (UpdateSplitView
  // with a ratio outside [0,1]).
  virtual bool SetSplitLayout(int64_t window,
                              const std::string& split,
                              bool horizontal) = 0;
  // The first pane's share of a pair, in [0,1] (UpdateSplitView with no
  // layout; the framework writes the pair's shares as ratio, 1 - ratio).
  virtual bool SetSplitRatio(int64_t window,
                             const std::string& split,
                             double ratio) = 0;
  // Adds `tab`, which is in no split, to `split` as pane `slot` (clamped to
  // the end): AddTabToSplitById (phi_framework_api.h:889-897). The tab moves
  // next to the split and takes its group; the active tab stays. False once
  // the split holds four panes, for an unknown id, an agent's drive or no
  // framework.
  virtual bool AddTabToSplit(int64_t window,
                             const std::string& split,
                             int32_t tab,
                             int slot) = 0;
  // Takes `tab` out of its split: the other panes stay split and the tab
  // lands right after them; a pair dissolves (RemoveTabFromSplitById,
  // phi_framework_api.h:898-901). False when the tab is in no split, an
  // agent's drive or no framework.
  virtual bool RemoveTabFromSplit(int64_t window, int32_t tab) = 0;
  // Moves `tab` to pane `slot` of its split (MoveTabInSplitById,
  // phi_framework_api.h:902-904). False when the tab is in no split or the
  // split has no such pane, an agent's drive or no framework.
  virtual bool MoveTabInSplit(int64_t window, int32_t tab, int slot) = 0;
  // Ends the split; every pane stays open (RemoveSplitById).
  virtual bool RemoveSplit(int64_t window, const std::string& split) = 0;
  // The colours of the window's split chrome (SetSplitViewStyle).
  virtual void SetSplitViewStyle(
      int64_t window,
      const phi_framework::SplitViewStyle& style) = 0;
  // Puts the tab into a new tab group (CreateTabGroupForTabs with that one
  // id). False when no group was made (an unknown tab, a pinned or tagged
  // tab, no framework).
  virtual bool CreateTabGroup(int64_t window, int32_t tab) = 0;
  // Puts the tabs into ONE new tab group (CreateTabGroupForTabs with those
  // ids) and returns the group's id, "" when no group was made (nothing could
  // be grouped, or no framework). "Group tabs opened from links" needs the
  // id to name the group at once and to remember it.
  virtual std::string CreateTabGroupOf(int64_t window,
                                       const std::vector<int32_t>& tabs) = 0;
  // The group operations by the group's id string (the snapshot's
  // TabGroupView id); each is the framework's call of the same name. False
  // for an unknown window or group, a refusal (collapsing the group that
  // holds every tab) or no framework. `title` "" gives the group its
  // automatic name; `color` is one of the nine names.
  virtual bool RenameTabGroup(int64_t window,
                              const std::string& group,
                              const std::string& title) = 0;
  virtual bool SetTabGroupColor(int64_t window,
                                const std::string& group,
                                const std::string& color) = 0;
  virtual bool SetTabGroupCollapsed(int64_t window,
                                    const std::string& group,
                                    bool collapsed) = 0;
  virtual bool UngroupTabGroup(int64_t window, const std::string& group) = 0;
  virtual bool CloseTabGroup(int64_t window, const std::string& group) = 0;
  // Adds the tab to the existing group (AddTabsToGroup with that id,
  // and its split partners' when it is a pane).
  virtual bool AddTabToGroup(int64_t window,
                             const std::string& group,
                             int32_t tab) = 0;
  // Takes the tab out of its group (RemoveTabsFromGroupByIds with that id,
  // and its split partners' when it is a pane). So does every group call that
  // names tabs: a split is never torn (FrameworkTabBackend, WidenToSplits).
  virtual bool RemoveTabFromGroup(int64_t window, int32_t tab) = 0;
  // Whether Chromium keeps the tab loaded (SetTabKeepLoaded).
  virtual bool SetTabKeepLoaded(int64_t window, int32_t tab, bool keep) = 0;
  // The address bar's suggestions (phi_framework_api.h, "Omnibox
  // autocomplete"): the window's results stream to the controller's
  // OnOmniboxResults until the query stops. OpenOmniboxMatch needs the last
  // result set to be live, so it comes before StopOmniboxQuery.
  virtual void StartOmniboxQuery(int64_t window,
                                 const std::string& text,
                                 bool prevent_inline) = 0;
  virtual void StopOmniboxQuery(int64_t window) = 0;
  virtual bool OpenOmniboxMatch(int64_t window,
                                int line,
                                OmniboxDisposition disposition) = 0;
  virtual void DeleteOmniboxMatch(int64_t window, int line) = 0;
  // The search URL of the engine `keyword` for `query` ("" when the profile has
  // no such engine, it cannot take a query, or `query` is blank), and
  // Chromium's "Space enters keyword search" setting (KeywordSearchUrl,
  // KeywordSpaceShortcutEnabled).
  virtual std::string KeywordSearchUrl(int64_t window,
                                       const std::string& keyword,
                                       const std::string& query) = 0;
  virtual bool KeywordSpaceShortcutEnabled(int64_t window) = 0;
  // The best history-backed favicon for a page URL (FaviconForUrlBgra);
  // false while there is none, in which case the framework fetches it and
  // says so with OnWindowChanged(kFaviconReady).
  virtual bool FaviconForUrl(int64_t window,
                             const std::string& url,
                             FaviconBitmap* out) = 0;
  // Asks the favicon database of the window's profile for the icon stored for
  // exactly `url`, anew on every call and never from the network. The request
  // id; one PinnedActions::OnStoredFavicon follows from a later task. 0 and no
  // answer when nothing was asked.
  virtual int64_t QueryStoredFavicon(int64_t window,
                                     const std::string& url) = 0;
  // SearchTabsDataJson(window): the profile's open tabs and recently closed
  // entries as the framework's JSON; "" without a framework.
  virtual std::string SearchTabsJson(int64_t window) = 0;
  // Restores the recently closed entry `session_id` into the Browser
  // `window` (OpenRecentlyClosedEntry); false when the framework refuses.
  virtual bool OpenRecentlyClosed(int64_t window, int64_t session_id) = 0;
  // Activates the tab `tab` (SearchTabsJson's "tabId") wherever it is in the
  // profile and brings its Browser forward (ActivateSearchTab); false when
  // the framework found no such tab.
  virtual bool ActivateSearchTab(int64_t tab) = 0;
  // The tab's favicon; false when it has none yet.
  virtual bool FaviconBgra(int64_t window, int32_t tab, FaviconBitmap* out) = 0;
  // The tab's cached page snapshot (TabThumbnailBgra: Chromium's hover-card
  // thumbnail, the buffer contract of the favicon's); false when nothing is
  // cached yet.
  virtual bool ThumbnailBgra(int64_t window,
                             int32_t tab,
                             FaviconBitmap* out) = 0;
  // The active page's "Not secure" cue ("http", "cert" or ""): the
  // framework's site menu read by NotSecureFromSiteMenu. Called for a page
  // at an http: or https: address only.
  virtual std::string NotSecure(int64_t window) = 0;
  // SiteMenuJson(window): the active page's address and connection state, as
  // the framework's JSON (ParseSiteMenu reads it); "" without a framework.
  virtual std::string SiteMenu(int64_t window) = 0;
  // ClearActiveSiteData(window, cookies): the active page's site's cookies
  // (true) or cache (false); false when the framework refuses (no active tab,
  // a page without a host) or there is no framework.
  virtual bool ClearSiteData(int64_t window, bool cookies) = 0;
  // SetActiveSiteContentBlocking(window, blocking): content blocking applies
  // to the active page's site (true) or the site is excepted (false); the page
  // takes it at its next load. False when the page has no such row
  // (SiteMenuJson) or there is no framework.
  virtual bool SetSiteContentBlocking(int64_t window, bool blocking) = 0;
  // ShowActiveSiteCertificate(window): Chromium's certificate viewer on the
  // active page's certificate (on Linux a dialog on that page's tab); false
  // when the page has none or there is no framework.
  virtual bool ShowSiteCertificate(int64_t window) = 0;
  // ListExtensionsJson(window): the extensions of the Browser's profile, each
  // with its action's state on that Browser's active tab, as the framework's
  // JSON; "" without a framework. The framework's list loads asynchronously:
  // the first read may be empty and OnExtensionsChanged says when to read
  // again.
  virtual std::string ExtensionsJson(int64_t window) = 0;
  // ExtensionIconBgra: the extension's default action icon (the API names no
  // window: the icon is the extension's); false while it has none (an
  // unknown id, an icon not decoded yet).
  virtual bool ExtensionIcon(const std::string& id, FaviconBitmap* out) = 0;
  // SetExtensionPinned: pins or unpins the extension's action for the profile
  // of the Browser `window`. The new state comes back through ExtensionsJson
  // after OnExtensionsChanged.
  virtual void SetExtensionPinned(int64_t window,
                                  const std::string& id,
                                  bool pinned) = 0;
  // CloseExtensionPopup: closes Chromium's action popup of the Browser
  // `window` when one is open (a no-op otherwise).
  virtual void CloseExtensionPopup(int64_t window) = 0;
  // CancelExtensionContextMenu: closes the context menu of `window` that
  // `request` opened, if it is still the open one; its `closed` still comes.
  virtual void CancelExtensionContextMenu(int64_t window, uint64_t request) = 0;
};

// Puts `tab` right after `anchor` in `anchor`'s group (or in none), unless
// the strip as it is now has it there already: what Mac's bridge does before
// it makes a split (tabs_proxy.cc ArrangeAroundAnchor), since the framework
// orders a split's panes by strip position. False when it is not there (no
// snapshot, no `anchor`, the move refused). The user's split and the
// agent's both go through it.
bool PlaceRightAfter(TabBackend& tabs,
                     int64_t window,
                     int32_t tab,
                     int32_t anchor);

// Opens `url` ("" for a new tab page) in a new foreground tab that pairs
// with `partner`, which is in no split, as a split: Mac openNewTabAsSplit
// (BrowserState+Split.swift:1976-2000, :2046-2063). The new tab stands right
// after its partner, in the partner's group, and stays the active one (Mac
// focuses it, :2195-2197); by strip order the partner is the left pane, the
// new tab the right (:2235-2238). Not placed by "Open new tabs"
// (:2212-2232). The new tab's id, 0 when none opened; a refused move leaves
// it open on its own, as Mac's timeout leaves its tab (:2063-2085).
int32_t OpenNewTabAsSplit(TabBackend& tabs,
                          int64_t window,
                          int32_t partner,
                          const std::string& url);

// Opens `urls` (two to four, in slot order) as a new split, stacked
// (`horizontal`) or side by side: Mac openURLsAsSplit
// (BrowserState+Split.swift:2380-2397, :2432-2475), which Duplicate Split and
// a split bookmark's press share. The first two open as new tabs where
// Chromium puts a new tab, the end of the strip ("Open new tabs" is not
// asked, BrowserState.swift:5452-5465), in no group, as a pair: the first is
// the left (top) pane and the second, which has the focus, the right (bottom).
// Each further address then opens in the foreground and joins at the end
// (:596-611, :2063), so the last pane is the active one. All in the
// caller's task, so the page is told of the finished split alone (the
// framework batches its tab changes). Every address gets a tab whatever
// happens to the split: when an open, the split or a join is refused, the
// remaining addresses still open, as normal tabs. The split's id; "" when a
// step failed.
std::string OpenPagesAsSplit(TabBackend& tabs,
                             int64_t window,
                             const std::vector<std::string>& urls,
                             bool horizontal);

}  // namespace phi_client

#endif  // CLIENT_TAB_BACKEND_H_
