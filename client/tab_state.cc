// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_state.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/history_route.h"
#include "client/i18n.h"

namespace phi_client {

namespace {

// The header promises non-null strings; a null one is read as "" anyway.
std::string Text(const char* text) {
  return text ? text : "";
}

// Mac String.isNTP (Tab.swift:1191-1193).
bool IsNewTabPage(const std::string& text) {
  return text.starts_with("chrome://newtab") ||
         text.starts_with("phi://newtab");
}

// Mac isUntitledNTPTitle (Tab.swift:735-741): the tab is on the new tab page
// and the title is empty or the raw address. Chromium's own title for that
// page, "New Tab" (new_tab_ui.cc:90-100), is no page title either.
bool IsUntitledNewTabPage(const std::string& title, const std::string& url) {
  return IsNewTabPage(url) &&
         (title.empty() || IsNewTabPage(title) || title == "New Tab");
}

}  // namespace

std::string NotSecureFromSiteMenu(const char* json) {
  if (!json) {
    return "";
  }
  // The framework writes the menu as one object (phi_site_menu.cc
  // SiteMenuInfo); the two members are read where it puts them.
  const std::optional<base::DictValue> menu =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!menu) {
    return "";
  }
  const std::string* security = menu->FindString("security");
  if (!security || *security != "insecure") {
    return "";
  }
  const std::string* url = menu->FindString("url");
  return url && url->starts_with("https:") ? "cert" : "http";
}

std::string CopyLinkText(const std::string& url) {
  constexpr char kChrome[] = "chrome://";
  if (!url.starts_with(kChrome)) {
    return url;
  }
  return "phi://" + url.substr(sizeof(kChrome) - 1);
}

const TabSplit* FindSplitOfTab(const std::vector<TabSplit>& splits,
                               int32_t tab) {
  for (const TabSplit& split : splits) {
    if (std::find(split.tabs.begin(), split.tabs.end(), tab) !=
        split.tabs.end()) {
      return &split;
    }
  }
  return nullptr;
}

std::string ActivePageColor(const phi_framework::WindowSnapshotView& view) {
  for (size_t i = 0; view.tabs && i < view.tab_count; ++i) {
    const phi_framework::TabSnapshotView& tab = view.tabs[i];
    if (!tab.active) {
      continue;
    }
    if (!tab.has_page_color ||
        tab.surface != phi_framework::TabSurface::kContent ||
        !Text(tab.split_id).empty() || IsNewTabPage(Text(tab.url))) {
      return "";
    }
    char hex[8];
    std::snprintf(hex, sizeof(hex), "#%06x", tab.page_color_argb & 0xFFFFFFu);
    return hex;
  }
  return "";
}

TabsSnapshot CopyWindowSnapshot(const phi_framework::WindowSnapshotView& view) {
  TabsSnapshot copy;
  int32_t active_origin = 0;
  if (view.tabs) {
    copy.items.reserve(view.tab_count);
    for (size_t i = 0; i < view.tab_count; ++i) {
      const phi_framework::TabSnapshotView& tab = view.tabs[i];
      if (tab.surface != phi_framework::TabSurface::kContent) {
        if (tab.active) {
          active_origin = tab.origin.value;
        }
        continue;
      }
      TabItem item;
      item.id = tab.id.value;
      item.title = Text(tab.title);
      item.url = Text(tab.url);
      item.visible_url = Text(tab.visible_url);
      item.tag = Text(tab.tag);
      item.active = tab.active;
      item.loading = tab.loading;
      item.unloaded = tab.unloaded;
      item.audible = tab.audible;
      item.muted = tab.audio_muted;
      item.group_id = Text(tab.group_id);
      item.split_id = Text(tab.split_id);
      if (item.active) {
        copy.nav.copy_url = CopyLinkText(item.url);
      }
      copy.items.push_back(std::move(item));
    }
  }
  if (view.groups) {
    copy.groups.reserve(view.group_count);
    for (size_t i = 0; i < view.group_count; ++i) {
      const phi_framework::GroupSnapshotView& group = view.groups[i];
      copy.groups.push_back(
          {Text(group.id), Text(group.title), group.color, group.collapsed});
    }
  }
  if (view.splits) {
    copy.splits.reserve(view.split_count);
    for (size_t i = 0; i < view.split_count; ++i) {
      const phi_framework::SplitSnapshotView& split = view.splits[i];
      TabSplit item;
      item.id = Text(split.id);
      item.horizontal = split.layout == phi_framework::SplitLayout::kHorizontal;
      if (split.tabs) {
        for (size_t pane = 0; pane < split.tab_count; ++pane) {
          item.tabs.push_back(split.tabs[pane].value);
        }
      }
      copy.splits.push_back(std::move(item));
      // A view without its appended shares has the pair of its ratio.
      copy.split_fractions.push_back(
          split.fractions && split.fraction_count > 0
              ? std::vector<double>(split.fractions,
                                    split.fractions + split.fraction_count)
              : std::vector<double>{split.ratio, 1.0 - split.ratio});
    }
  }
  copy.nav.url = Text(view.nav.url);
  copy.nav.title = Text(view.nav.title);
  copy.nav.can_go_back = view.nav.can_go_back;
  copy.nav.can_go_forward = view.nav.can_go_forward;
  copy.nav.loading = view.nav.loading;
  copy.nav.page_color = ActivePageColor(view);
  if (active_origin != 0) {
    // The surface's navigation state is not the origin's: only what the
    // origin's row says is known.
    copy.nav_of_surface = true;
    copy.nav = NavState();
    for (TabItem& item : copy.items) {
      if (item.id == active_origin) {
        item.active = true;
        copy.nav.url = item.url;
        copy.nav.title = item.title;
        copy.nav.copy_url = CopyLinkText(item.url);
        copy.nav.loading = item.loading;
      }
    }
  }
  return copy;
}

void NameIncognitoNewTabs(TabsSnapshot* snapshot) {
  // Mac Tab.incognitoNewTabTitle (Tab.swift:721-723).
  const std::string kName(i18n::T("common.newTabPage.incognitoTitle"));
  for (TabItem& item : snapshot->items) {
    if (IsUntitledNewTabPage(item.title, item.url)) {
      item.title = kName;
    }
  }
  if (IsUntitledNewTabPage(snapshot->nav.title, snapshot->nav.url)) {
    snapshot->nav.title = kName;
  }
}

void NameHistoryTabs(TabsSnapshot* snapshot) {
  for (TabItem& item : snapshot->items) {
    if (HistoryRouteOf(item.visible_url) != HistoryRoute::kNone) {
      item.title = std::string(i18n::T(kHistoryTabTitle));
    }
  }
}

void NameDownloadsTabs(TabsSnapshot* snapshot) {
  for (TabItem& item : snapshot->items) {
    if (IsDownloadsRoute(item.visible_url)) {
      item.title = std::string(i18n::T(kDownloadsTabTitle));
    }
  }
}

}  // namespace phi_client
