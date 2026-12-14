// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_LINK_TAB_GROUPING_H_
#define CLIENT_LINK_TAB_GROUPING_H_

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

// "Group tabs opened from links" (Mac BrowserState.swift:3783-3897,
// groupTabOpenedFromLinkIfNeeded): a link the user opened in a new tab on
// purpose forms a tab group with the tab it came from.

// What PhiFrameworkDelegate::OnUserOpenedLinkTab said.
struct LinkOpenedTab {
  int64_t window = 0;
  int32_t tab = 0;
  int32_t opener = 0;
  std::string search_terms;  // The opener's, "" when it shows no results page.
};

// What the window shows now and whether the rule applies to it.
struct LinkGroupingView {
  // The setting is on and the window is a regular Space or an Incognito
  // window, never an agent Space (Mac windowAllowsGroupingTabsOpenedFromLinks,
  // BrowserState.swift:3877-3884).
  bool applies = false;
  // Every tab of the window in strip order, whatever its kind.
  const std::vector<TabItem>& items;
  // The tabs of the normal list (not the pinned grid, not the bookmark
  // section): the subset of `items` that may be in a group.
  const std::vector<TabItem>& normal;
  const std::vector<TabGroup>& groups;
};

// The group's name, set once at creation (Mac groupName(forOpener:),
// BrowserState.swift:3888-3896): the search terms, else the opener's title
// trimmed, else its site as Mac shows it (URLProcessor.displayName,
// URLProcessor.swift:65-76: the host without "www."), else "" (the automatic
// name).
std::string LinkGroupName(const std::string& search_terms,
                          const std::string& opener_title,
                          const std::string& opener_url);

// Where a tab opened from a link of a pinned tab or a bookmark tab stands
// (Mac NativeTabDecisionEngine.insertionIndex with a hidden opener,
// NativeTabDecisionEngine.swift:411-421, :453-463): after the last tab of the
// normal list that descends from that opener (hiddenOpenerInsertionIndex,
// :515-526; the chain of openers, :643-659), first in the list when none
// does, and past the group when that last one is inside one. Foreground and
// background links alike, whether or not they are grouped. Links of normal tabs
// stay where Chromium put them.
class LinkTabPlacement {
 public:
  // One link the user opened. `items` is every tab of the window in strip
  // order, `normal` the normal list. Remembers the opener (the snapshot does
  // not carry it) and places the tab with the backend's calls; a refused call
  // leaves things as they are.
  void OnLinkTab(const LinkOpenedTab& opened,
                 const std::vector<TabItem>& items,
                 const std::vector<TabItem>& normal,
                 TabBackend& backend);

 private:
  // The opener of each tab opened from a link: window -> tab -> opener.
  // Memory only. A closed tab's entry stays: the chain through it still
  // reaches its opener, as Chromium hands a closed tab's children to that
  // opener.
  std::map<int64_t, std::map<int32_t, int32_t>> openers_;
};

class LinkTabGrouping {
 public:
  // Applies the rule to one opened link with the backend's calls; a refused
  // call leaves things as they are (nothing is drawn before the snapshot
  // answers).
  void OnLinkTab(const LinkOpenedTab& opened,
                 const LinkGroupingView& view,
                 TabBackend& backend);

 private:
  // Pinned and bookmark openers never join a group: the group their first
  // link formed, by (window, opener tab). Memory only (Mac
  // groupTokenByPinnedOrBookmarkOpenerTabId, BrowserState.swift:3783-3786).
  std::map<std::pair<int64_t, int32_t>, std::string> by_opener_;
};

}  // namespace phi_client

#endif  // CLIENT_LINK_TAB_GROUPING_H_
