// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/link_tab_grouping.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

const TabItem* Find(const std::vector<TabItem>& tabs, int32_t id) {
  for (const TabItem& tab : tabs) {
    if (tab.id == id) {
      return &tab;
    }
  }
  return nullptr;
}

bool HasGroup(const std::vector<TabGroup>& groups, const std::string& id) {
  return std::any_of(groups.begin(), groups.end(),
                     [&](const TabGroup& group) { return group.id == id; });
}

// Whether `tab` was opened from `ancestor`, directly or through tabs opened
// from it (Mac isDescendant, NativeTabDecisionEngine.swift:643-659).
bool Descends(const std::map<int32_t, int32_t>& openers,
              int32_t tab,
              int32_t ancestor) {
  std::set<int32_t> seen;
  for (auto it = openers.find(tab);
       it != openers.end() && seen.insert(it->second).second;
       it = openers.find(it->second)) {
    if (it->second == ancestor) {
      return true;
    }
  }
  return false;
}

std::string Trimmed(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

// Mac URLProcessor.displayName(for:) (URLProcessor.swift:65-76): the host
// without a leading "www."; the address itself when it has no host; "" for a
// chrome-extension address.
std::string SiteOf(const std::string& url) {
  if (url.starts_with("chrome-extension:")) {
    return "";
  }
  const size_t scheme = url.find("://");
  if (scheme == std::string::npos || scheme == 0) {
    return url;
  }
  const size_t start = scheme + 3;
  const size_t end = url.find_first_of("/?#", start);
  std::string host = url.substr(
      start, end == std::string::npos ? std::string::npos : end - start);
  if (const size_t at = host.rfind('@'); at != std::string::npos) {
    host.erase(0, at + 1);
  }
  if (const size_t colon = host.rfind(':');
      colon != std::string::npos &&
      host.find(']', colon) == std::string::npos) {
    host.erase(colon);
  }
  if (host.empty()) {
    return url;
  }
  return host.starts_with("www.") ? host.substr(4) : host;
}

}  // namespace

std::string LinkGroupName(const std::string& search_terms,
                          const std::string& opener_title,
                          const std::string& opener_url) {
  if (!search_terms.empty()) {
    return search_terms;
  }
  const std::string title = Trimmed(opener_title);
  return title.empty() ? SiteOf(opener_url) : title;
}

void LinkTabPlacement::OnLinkTab(const LinkOpenedTab& opened,
                                 const std::vector<TabItem>& items,
                                 const std::vector<TabItem>& normal,
                                 TabBackend& backend) {
  std::map<int32_t, int32_t>& openers = openers_[opened.window];
  openers[opened.tab] = opened.opener;
  // Only a new tab of the normal list, not in a group, whose opener is in the
  // window but not in that list: a pinned tab or a bookmark tab.
  const TabItem* tab = Find(normal, opened.tab);
  if (!tab || !tab->group_id.empty() || !Find(items, opened.opener) ||
      Find(normal, opened.opener)) {
    return;
  }
  std::vector<TabItem> others = normal;
  std::erase_if(others,
                [&](const TabItem& item) { return item.id == opened.tab; });
  const auto last =
      std::find_if(others.rbegin(), others.rend(), [&](const TabItem& item) {
        return Descends(openers, item.id, opened.opener);
      });
  // The backend call is last: it may re-enter and change `items`.
  if (last == others.rend()) {
    if (!others.empty() && normal.front().id != opened.tab) {
      backend.PlaceNewTabBefore(opened.window, opened.tab, others.front().id);
    }
    return;
  }
  // Not into the middle of a group that goes on: past its last member (Mac
  // relocateInterloperOutOfGroupRun, BrowserState.swift:8211-8240; the
  // framework would put such a move before the group).
  auto anchor = std::prev(last.base());
  while (!anchor->group_id.empty() && std::next(anchor) != others.end() &&
         std::next(anchor)->group_id == anchor->group_id) {
    ++anchor;
  }
  // Where the new tab would be if it already followed the anchor.
  const size_t behind = static_cast<size_t>(anchor - others.begin()) + 1;
  if (normal[behind].id != opened.tab) {
    // PlaceNewTabBefore has no "after": before the next tab it would land
    // before that tab's whole group.
    backend.MoveTabAfter(opened.window, opened.tab, anchor->id, "");
  }
}

void LinkTabGrouping::OnLinkTab(const LinkOpenedTab& opened,
                                const LinkGroupingView& view,
                                TabBackend& backend) {
  if (!view.applies) {
    return;
  }
  // A tab that arrived in a group inherited its opener's (Chromium's rule),
  // and it must be in the normal list (Mac :3797-3806).
  const TabItem* tab = Find(view.normal, opened.tab);
  const TabItem* opener = Find(view.items, opened.opener);
  if (!tab || !tab->group_id.empty() || !opener) {
    return;
  }
  const std::string name =
      LinkGroupName(opened.search_terms, opener->title, opener->url);
  const auto key = std::make_pair(opened.window, opened.opener);
  const TabItem* normal_opener = Find(view.normal, opened.opener);
  if (!normal_opener) {
    // A pinned tab or a bookmark tab (Mac :3840-3866). Entries whose group is
    // gone or whose opener is no live tab are dropped before each use.
    for (auto it = by_opener_.begin(); it != by_opener_.end();) {
      if (it->first.first == opened.window &&
          (!Find(view.items, it->first.second) ||
           !HasGroup(view.groups, it->second))) {
        it = by_opener_.erase(it);
      } else {
        ++it;
      }
    }
    const auto known = by_opener_.find(key);
    if (known != by_opener_.end()) {
      backend.AddTabToGroup(opened.window, known->second, opened.tab);
      return;
    }
    const std::string group =
        backend.CreateTabGroupOf(opened.window, {opened.tab});
    if (group.empty()) {
      return;
    }
    by_opener_[key] = group;
    if (!name.empty()) {
      backend.RenameTabGroup(opened.window, group, name);
    }
    return;
  }
  // A normal opener must be in no group (Mac :3813-3823).
  if (!normal_opener->group_id.empty()) {
    return;
  }
  const std::string group =
      backend.CreateTabGroupOf(opened.window, {opened.opener, opened.tab});
  if (!group.empty() && !name.empty()) {
    backend.RenameTabGroup(opened.window, group, name);
  }
}

}  // namespace phi_client
