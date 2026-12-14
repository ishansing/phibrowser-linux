// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_HISTORY_TAB_PAGES_H_
#define CLIENT_HISTORY_TAB_PAGES_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/history_route.h"

namespace phi_client {

// The bundle page a History tab shows (ui/history.html).
inline constexpr char kHistoryPagePath[] = "history.html";
// The bundle page a downloads tab shows (ui/downloads.html).
inline constexpr char kDownloadsPagePath[] = "downloads.html";

// Which bundle page a panel shows.
enum class TabPage { kHistory, kDownloads };

// Told of each page panel the module made and of its end, so that the
// panel's page can be connected to what it shows. Neither call may call back
// into the module.
class HistoryPanelObserver {
 public:
  virtual ~HistoryPanelObserver() = default;
  // `panel` of `shell` was made for a tab of the Browser `window` and shows
  // `page`; its page is loading and nothing has shown it yet.
  virtual void OnHistoryPanelMade(phi_framework::ShellId shell,
                                  int32_t panel,
                                  int64_t window,
                                  TabPage page) = 0;
  // `panel` is destroyed, or went with its shell. Its id is never reused.
  virtual void OnHistoryPanelGone(int32_t panel) = 0;
  // The sub-page a History `panel`'s tab asks for (kVisits or kArchived):
  // right after OnHistoryPanelMade, and whenever the tab's address moves to
  // the other sub-page. Never for a downloads panel.
  virtual void OnHistoryPanelRoute(int32_t panel, HistoryRoute route) = 0;
};

// A tab on the History route shows the client's History page over its pane,
// in a page panel of its Phi window (shell header rule 58), as Mac puts its
// native page in place of the pane's web view (WebContentViewController.
// swift:1711-1791, :1964-2001), and a tab on the downloads route the
// client's downloads page (Linux's own page, as Mac's All Downloads list; Mac
// has none at this address). One panel per tab on a route: made when
// the tab is first on screen in a Browser that keeps profile data, destroyed
// when the tab leaves the route, moves between the History and the downloads
// page, closes or leaves its Browser (Mac drops its
// controller, hideNativePageIfNeeded :2056-2066, and makes a new one when the
// tab comes back, ensureNativePageController :1933-1951). Linux keeps the panel
// when the address moves between the two History pages and tells the observer
// the new sub-page (a Linux choice). The framework
// hides a shown panel by itself and never shows it again, so every change of
// what a Phi window shows (OnFocus) shows its panels again. UI thread; every
// host call may re-enter.
class HistoryTabPages {
 public:
  // `host` and `observer` (null: nobody) outlive the module.
  explicit HistoryTabPages(phi_framework::PhiLinuxShellHost& host,
                           HistoryPanelObserver* observer = nullptr);
  HistoryTabPages(const HistoryTabPages&) = delete;
  HistoryTabPages& operator=(const HistoryTabPages&) = delete;

  struct Tab {
    int32_t id = 0;
    // The tab's committed address (the snapshot's url). Linux differs from
    // Mac, which routes by tab.url (pending address included) and covers the
    // pane until the new page paints (WebContentViewController.swift:
    // 1783-1785, :2012-2045): here the History page stays over the tab
    // while a new address loads and goes when it commits, with no cover.
    std::string url;
  };
  // The tabs `window`, a Browser of `shell`'s Phi window (presented or not),
  // holds now, in any order.
  void OnWindowTabs(phi_framework::ShellId shell,
                    int64_t window,
                    const std::vector<Tab>& tabs);

  // What `shell`'s Phi window shows now: its presented instance `window` (0:
  // none), whether that Browser is off the record (an incognito Phi window
  // or an Incognito Space: Mac shows no native page there,
  // WebContentViewController.swift:1928-1931), its focused tab and the tabs
  // on screen (the panes of the focused tab's split, else the focused tab).
  // A panel shown, or shown again, over the focused tab takes the keyboard
  // (Mac focusWebContent :768-785, only the focused tab's :776-781) unless
  // `may_take_keyboard` is false (the overlay or the shell page holds it).
  // Its tabs must have been given to OnWindowTabs first.
  void OnFocus(phi_framework::ShellId shell,
               int64_t window,
               bool off_the_record,
               int32_t focused_tab,
               const std::vector<int32_t>& on_screen,
               bool may_take_keyboard);

  // The keyboard goes to `focused_tab`'s panel when it is shown (Mac
  // focusWebContent, WebContentViewController.swift:768-785). True when it
  // did.
  bool Focus(phi_framework::ShellId shell, int32_t focused_tab);

  // The tab a live panel shows its page over, for the page's actions on its
  // own tab (Mac NativeHistoryViewController.swift:21-34 hostTab).
  struct PanelTab {
    phi_framework::ShellId shell = 0;
    int64_t window = 0;
    int32_t tab = 0;
  };
  // nullopt for a panel the module does not hold (never made, or gone).
  std::optional<PanelTab> TabOfPanel(int32_t panel) const;

  // The live panels (History and downloads) of `window`'s tabs, in the
  // order of their tabs' ids.
  std::vector<int32_t> PanelsOf(int64_t window) const;

  // A Browser is closing: its tabs' panels go.
  void OnBrowserClosing(int64_t window);
  // A shell closed: the framework destroyed its panels; they are forgotten
  // without a call.
  void OnShellClosed(phi_framework::ShellId shell);

 private:
  // The page a tab's address asks for: none, one of the History route's two,
  // or the downloads page.
  enum class Route { kNone, kVisits, kArchived, kDownloads };
  static Route RouteOf(std::string_view url);
  // Which bundle page a route's panel shows.
  static TabPage PageOf(Route route);
  // The History sub-page a route asks for (kNone for the downloads page).
  static HistoryRoute HistoryRouteFor(Route route);

  struct Page {
    phi_framework::ShellId shell = 0;
    int64_t window = 0;
    Route route = Route::kNone;
    // 0 until the tab is first on screen.
    int32_t panel = 0;
    // The last ShowPagePanel answered true and nothing since may have hidden
    // it.
    bool shown = false;
  };
  struct Shown {
    int64_t window = 0;
    int32_t focused = 0;
    std::vector<int32_t> on_screen;
    friend bool operator==(const Shown&, const Shown&) = default;
  };

  // Destroys `page`'s panel, if it has one.
  void DestroyPanel(const Page& page);

  phi_framework::PhiLinuxShellHost& host_;
  HistoryPanelObserver* const observer_;
  // Tab -> its page, for every tab on the route.
  std::map<int32_t, Page> pages_;
  std::map<phi_framework::ShellId, Shown> shown_;
};

}  // namespace phi_client

#endif  // CLIENT_HISTORY_TAB_PAGES_H_
