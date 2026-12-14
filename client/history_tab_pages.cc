// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/history_tab_pages.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_ids.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/history_route.h"

namespace phi_client {

TabPage HistoryTabPages::PageOf(Route route) {
  return route == Route::kDownloads ? TabPage::kDownloads : TabPage::kHistory;
}

HistoryRoute HistoryTabPages::HistoryRouteFor(Route route) {
  switch (route) {
    case Route::kVisits:
      return HistoryRoute::kVisits;
    case Route::kArchived:
      return HistoryRoute::kArchived;
    case Route::kNone:
    case Route::kDownloads:
      break;
  }
  return HistoryRoute::kNone;
}

HistoryTabPages::Route HistoryTabPages::RouteOf(std::string_view url) {
  if (IsDownloadsRoute(url)) {
    return Route::kDownloads;
  }
  switch (HistoryRouteOf(url)) {
    case HistoryRoute::kVisits:
      return Route::kVisits;
    case HistoryRoute::kArchived:
      return Route::kArchived;
    case HistoryRoute::kNone:
      break;
  }
  return Route::kNone;
}

HistoryTabPages::HistoryTabPages(phi_framework::PhiLinuxShellHost& host,
                                 HistoryPanelObserver* observer)
    : host_(host), observer_(observer) {}

void HistoryTabPages::OnWindowTabs(phi_framework::ShellId shell,
                                   int64_t window,
                                   const std::vector<Tab>& tabs) {
  // What goes is taken out first and destroyed after: a host call may
  // re-enter.
  std::vector<Page> gone;
  std::vector<std::pair<int32_t, HistoryRoute>> moved;
  std::map<int32_t, Route> routes;
  for (const Tab& tab : tabs) {
    routes[tab.id] = RouteOf(tab.url);
  }
  // This Browser's tabs that left it or the route. A tab that moved from one
  // History page to the other keeps its panel and its page is told (Linux
  // differs from Mac's new controller, ensureNativePageController
  // :1933-1951; a Linux choice).
  for (auto it = pages_.begin(); it != pages_.end();) {
    const auto now = routes.find(it->first);
    const bool here = it->second.window == window;
    if (here && (now == routes.end() || now->second == Route::kNone)) {
      gone.push_back(it->second);
      it = pages_.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& [tab, route] : routes) {
    if (route == Route::kNone) {
      continue;
    }
    auto [it, added] = pages_.try_emplace(tab);
    Page& page = it->second;
    if (!added &&
        (page.shell != shell || PageOf(page.route) != PageOf(route))) {
      // Moved into another Phi window, whose panel belonged to the old one,
      // or between the History and the downloads page, which another panel
      // shows.
      gone.push_back(page);
      page = Page();
    }
    page.shell = shell;
    page.window = window;  // A tab moved between Browsers keeps its panel.
    if (page.route != route && page.panel != 0) {
      moved.emplace_back(page.panel, HistoryRouteFor(route));
    }
    page.route = route;
  }
  for (const Page& page : gone) {
    DestroyPanel(page);
  }
  if (observer_) {
    for (const auto& [panel, route] : moved) {
      observer_->OnHistoryPanelRoute(panel, route);
    }
  }
}

void HistoryTabPages::OnFocus(phi_framework::ShellId shell,
                              int64_t window,
                              bool off_the_record,
                              int32_t focused_tab,
                              const std::vector<int32_t>& on_screen,
                              bool may_take_keyboard) {
  const Shown now{window, focused_tab, on_screen};
  auto [last, added] = shown_.try_emplace(shell, now);
  if (!added && !(last->second == now)) {
    last->second = now;
    // The framework hid what left the screen or the presented instance
    // (rule 58); what is still there was moved. Every panel of the window is
    // shown again where it is on screen.
    for (auto& [tab, page] : pages_) {
      if (page.shell == shell) {
        page.shown = false;
      }
    }
  }
  if (window == 0 || off_the_record) {
    return;
  }
  for (const int32_t tab : on_screen) {
    auto found = pages_.find(tab);
    if (found == pages_.end() || found->second.shell != shell ||
        found->second.window != window) {
      continue;
    }
    if (found->second.panel == 0) {
      const TabPage kind = PageOf(found->second.route);
      const int32_t panel = host_.CreatePagePanel(
          shell,
          kind == TabPage::kDownloads ? kDownloadsPagePath : kHistoryPagePath);
      if (panel == 0) {
        continue;  // Refused: tried again at the next change.
      }
      // Looked up again: the call may have re-entered.
      found = pages_.find(tab);
      if (found == pages_.end() || found->second.shell != shell ||
          found->second.panel != 0) {
        host_.DestroyPagePanel(shell, panel);
        continue;
      }
      found->second.panel = panel;
      if (observer_) {
        observer_->OnHistoryPanelMade(shell, panel, window, kind);
        if (kind == TabPage::kHistory) {
          observer_->OnHistoryPanelRoute(panel,
                                         HistoryRouteFor(found->second.route));
        }
      }
    }
    if (found->second.shown) {
      continue;
    }
    const int32_t panel = found->second.panel;
    const bool shown =
        host_.ShowPagePanel(shell, panel, window, phi_framework::TabId(tab),
                            phi_framework::kPagePanelOverTab,
                            /*focus=*/may_take_keyboard && tab == focused_tab);
    found = pages_.find(tab);
    if (found != pages_.end() && found->second.panel == panel) {
      found->second.shown = shown;
    }
  }
}

bool HistoryTabPages::Focus(phi_framework::ShellId shell, int32_t focused_tab) {
  const auto found = pages_.find(focused_tab);
  if (found == pages_.end() || found->second.shell != shell ||
      found->second.panel == 0 || !found->second.shown) {
    return false;
  }
  host_.FocusPagePanel(shell, found->second.panel);
  return true;
}

void HistoryTabPages::OnBrowserClosing(int64_t window) {
  std::vector<Page> gone;
  for (auto it = pages_.begin(); it != pages_.end();) {
    if (it->second.window == window) {
      gone.push_back(it->second);
      it = pages_.erase(it);
    } else {
      ++it;
    }
  }
  for (const Page& page : gone) {
    DestroyPanel(page);
  }
}

std::optional<HistoryTabPages::PanelTab> HistoryTabPages::TabOfPanel(
    int32_t panel) const {
  if (panel == 0) {
    return std::nullopt;
  }
  for (const auto& [tab, page] : pages_) {
    if (page.panel == panel) {
      return PanelTab{page.shell, page.window, tab};
    }
  }
  return std::nullopt;
}

std::vector<int32_t> HistoryTabPages::PanelsOf(int64_t window) const {
  std::vector<int32_t> panels;
  for (const auto& [tab, page] : pages_) {
    if (page.window == window && page.panel != 0) {
      panels.push_back(page.panel);
    }
  }
  return panels;
}

void HistoryTabPages::OnShellClosed(phi_framework::ShellId shell) {
  for (const auto& [tab, page] : pages_) {
    if (page.shell == shell && page.panel != 0 && observer_) {
      observer_->OnHistoryPanelGone(page.panel);
    }
  }
  std::erase_if(pages_, [shell](const auto& entry) {
    return entry.second.shell == shell;
  });
  shown_.erase(shell);
}

void HistoryTabPages::DestroyPanel(const Page& page) {
  if (page.panel != 0) {
    if (observer_) {
      observer_->OnHistoryPanelGone(page.panel);
    }
    host_.DestroyPagePanel(page.shell, page.panel);
  }
}

}  // namespace phi_client
