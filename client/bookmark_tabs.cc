// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/bookmark_tabs.h"
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "client/bookmark_store.h"
#include "client/tab_state.h"

#include <map>

namespace phi_client {

BookmarkView BuildBookmarkView(
    const std::vector<BookmarkNode>& nodes,
    const std::vector<TabItem>& tabs,
    const std::set<std::string>& expanded,
    bool root_collapsed,
    const std::string& title,
    const std::map<std::string, std::string>& bound_splits) {
  BookmarkView view;
  std::set<std::string> bookmarks;
  // The split id of each bound split bookmark of this tree.
  std::map<std::string, std::string> bookmark_of_split;
  for (const BookmarkNode& node : nodes) {
    if (!node.folder) {
      bookmarks.insert(node.guid);
      const auto bound = bound_splits.find(node.guid);
      if (bound != bound_splits.end() && !bound->second.empty()) {
        bookmark_of_split[bound->second] = node.guid;
      }
    }
  }
  // A bound split's panes, in strip order, are its bookmark's.
  std::map<std::string, std::vector<const TabItem*>> panes_of;
  for (const TabItem& tab : tabs) {
    const auto bound = tab.split_id.empty()
                           ? bookmark_of_split.end()
                           : bookmark_of_split.find(tab.split_id);
    if (bound != bookmark_of_split.end()) {
      panes_of[bound->second].push_back(&tab);
    }
  }
  // The first tab of each mark is the row's; the rest stay normal tabs.
  std::map<std::string, const TabItem*> tab_of;
  for (const TabItem& tab : tabs) {
    const auto bound = tab.split_id.empty()
                           ? bookmark_of_split.end()
                           : bookmark_of_split.find(tab.split_id);
    if (bound != bookmark_of_split.end()) {
      continue;
    }
    if (!tab.tag.empty() && bookmarks.count(tab.tag) &&
        !panes_of.count(tab.tag) && tab_of.emplace(tab.tag, &tab).second) {
      continue;
    }
    view.normal.push_back(tab);
  }

  view.section.shown = !nodes.empty();
  view.section.title = title;
  view.section.expanded = !root_collapsed;
  struct Place {
    int level;
    bool shows_children;
  };
  std::map<std::string, Place> placed;
  for (const BookmarkNode& node : nodes) {
    const auto parent = placed.find(node.parent);
    const bool top = node.parent.empty() || parent == placed.end();
    const int level = top ? 1 : parent->second.level + 1;
    const bool visible = top ? !root_collapsed : parent->second.shows_children;
    const bool open = node.folder && expanded.count(node.guid) > 0;
    placed[node.guid] = {level, visible && open};
    BookmarkRow row;
    row.node = node;
    row.level = level;
    row.expanded = open;
    const auto panes = panes_of.find(node.guid);
    const auto bound = tab_of.find(node.guid);
    const TabItem* first = panes != panes_of.end() ? panes->second.front()
                           : bound != tab_of.end() ? bound->second
                                                   : nullptr;
    if (first) {
      const TabItem& tab = *first;
      row.tab = tab.id;
      row.active = tab.active;
      if (panes != panes_of.end()) {
        for (const TabItem* pane : panes->second) {
          row.active = row.active || pane->active;
          if (pane != first) {
            row.pane_tabs.push_back({pane->id, pane->favicon, pane->unloaded,
                                     pane->audible, pane->muted, pane->agent});
          }
        }
      }
      row.unloaded = tab.unloaded;
      row.audible = tab.audible;
      row.muted = tab.muted;
      row.favicon = tab.favicon;
      row.tab_url = tab.url;
      row.agent = tab.agent;
      view.bound.push_back(row);
    }
    if (visible) {
      view.section.rows.push_back(std::move(row));
    }
  }
  return view;
}

}  // namespace phi_client
